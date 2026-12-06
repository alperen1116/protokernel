/* npk - Neutron package manager (local .npk files only, no network)
 *   npk avail                 list packages found in /usr/share/packages, /home/user and /tmp
 *   npk list                  list installed packages
 *   npk info NAME|FILE        show package details
 *   npk install [-f] NAME|FILE   install or upgrade (-f overwrites existing files)
 *   npk remove NAME           remove an installed package
 *   npk files NAME            list the files of an installed package */
#include <dirent.h>
#include <sys/stat.h>
#include "../npk.h"

static const char *dirs[] = { "/usr/share/packages", "/home/user", "/tmp", 0 };
static const char *keep[] = { "/", "/usr", "/bin", "/etc", "/home", "/home/user", "/var", "/var/lib", "/tmp", "/usr/bin", "/usr/share", "/usr/lib", 0 };

static void mkdir_p(const char *path) {
    char t[256]; snprintf(t, sizeof t, "%s", path);
    for (char *p = t + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(t, 0755); *p = '/'; }
    mkdir(t, 0755);
}
static int resolve(const char *arg, char *out, size_t n) {
    if (strchr(arg, '/') || (strlen(arg) > 4 && !strcmp(arg + strlen(arg) - 4, ".npk"))) {
        if (access(arg, R_OK)) return -1;
        snprintf(out, n, "%s", arg); return 0;
    }
    for (int i = 0; dirs[i]; i++) { snprintf(out, n, "%s/%s.npk", dirs[i], arg); if (!access(out, R_OK)) return 0; }
    return -1;
}
static int readn(int fd, void *b, size_t n) {
    size_t got = 0;
    while (got < n) { ssize_t r = read(fd, (char *)b + got, n - got); if (r <= 0) return -1; got += (size_t)r; }
    return 0;
}
static int path_ok(const char *p) {
    size_t n = strlen(p);
    if (n < 2 || n > 200 || p[0] != '/' || strstr(p, "..") || !strncmp(p, "/dev", 4) || !strncmp(p, NPK_DB, strlen(NPK_DB))) return 0;
    return 1;
}
static char *slurp(const char *path) {
    int fd = open(path, O_RDONLY); if (fd < 0) return 0;
    long sz = (long)lseek(fd, 0, 2); lseek(fd, 0, 0);
    char *b = malloc((size_t)sz + 1); if (!b) { close(fd); return 0; }
    long got = 0; while (got < sz) { ssize_t r = read(fd, b + got, (size_t)(sz - got)); if (r <= 0) break; got += r; }
    b[got] = 0; close(fd); return b;
}
static void rmdirs_up(const char *file) {
    char t[256]; snprintf(t, sizeof t, "%s", file);
    for (;;) {
        char *s = strrchr(t, '/'); if (!s || s == t) return;
        *s = 0;
        for (int i = 0; keep[i]; i++) if (!strcmp(t, keep[i])) return;
        if (rmdir(t) < 0) return;
    }
}
static int remove_pkg(const char *name, int quiet) {
    char lp[96]; snprintf(lp, sizeof lp, NPK_DB "/%s.list", name);
    char *l = slurp(lp);
    if (!l) { if (!quiet) fprintf(stderr, "npk: %s is not installed\n", name); return 1; }
    int n = 0; char *body = strstr(l, "\n---\n"); body = body ? body + 5 : l;
    for (char *p = strtok(body, "\n"); p; p = strtok(NULL, "\n"))
        if (path_ok(p) && unlink(p) == 0) { rmdirs_up(p); n++; }
    unlink(lp); free(l);
    if (!quiet) printf("removed %s (%d files)\n", name, n);
    return 0;
}
static int install(const char *arg, int force) {
    char path[256]; struct npkhdr h;
    if (resolve(arg, path, sizeof path) < 0) { fprintf(stderr, "npk: cannot find package '%s'\n", arg); return 1; }
    if (npk_header(path, &h) < 0) { fprintf(stderr, "npk: %s: not a valid package\n", path); return 1; }
    int fd = open(path, O_RDONLY);
    if (fd < 0) { perror(path); return 1; }
    /* pass 1: validate every entry, nothing is written yet */
    char *oldlist = npk_installed(h.name) ? ({ char lp[96]; snprintf(lp, sizeof lp, NPK_DB "/%s.list", h.name); slurp(lp); }) : 0;
    lseek(fd, h.off, 0);
    long pos = h.off; int files = 0;
    for (; pos < h.size;) {
        unsigned char eh[9];
        if (readn(fd, eh, 9) < 0) { fprintf(stderr, "npk: truncated package\n"); return 1; }
        unsigned short plen = (unsigned short)(eh[3] | eh[4] << 8); unsigned dlen = eh[5] | eh[6] << 8 | eh[7] << 16 | (unsigned)eh[8] << 24;
        char p[256];
        if (plen >= sizeof p || readn(fd, p, plen) < 0) { fprintf(stderr, "npk: corrupt package\n"); return 1; }
        p[plen] = 0;
        if (!path_ok(p)) { fprintf(stderr, "npk: refusing unsafe path '%s'\n", p); return 1; }
        if (eh[0] == 'F') {
            files++;
            if (!force && !access(p, F_OK) && !(oldlist && strstr(oldlist, p))) { fprintf(stderr, "npk: %s already exists (use -f to overwrite)\n", p); return 1; }
        } else if (eh[0] != 'D') { fprintf(stderr, "npk: corrupt package\n"); return 1; }
        if (lseek(fd, dlen, 1) < 0) return 1;
        pos += 9 + plen + dlen;
        if (pos > h.size) { fprintf(stderr, "npk: truncated package\n"); return 1; }
    }
    if (oldlist) { remove_pkg(h.name, 1); free(oldlist); }
    /* pass 2: extract */
    mkdir_p(NPK_DB);
    char lp[96]; snprintf(lp, sizeof lp, NPK_DB "/%s.list", h.name);
    FILE *lf = fopen(lp, "w");
    if (!lf) { perror(lp); return 1; }
    fprintf(lf, "version: %s\ndesc: %s\nrun: %s\n---\n", h.version, h.desc, h.run);
    lseek(fd, h.off, 0);
    static char buf[16384]; int done = 0;
    for (pos = h.off; pos < h.size;) {
        unsigned char eh[9]; readn(fd, eh, 9);
        unsigned short plen = (unsigned short)(eh[3] | eh[4] << 8); unsigned dlen = eh[5] | eh[6] << 8 | eh[7] << 16 | (unsigned)eh[8] << 24;
        unsigned mode = eh[1] | eh[2] << 8; char p[256]; readn(fd, p, plen); p[plen] = 0;
        if (eh[0] == 'D') { mkdir_p(p); }
        else {
            char dir[256]; snprintf(dir, sizeof dir, "%s", p); char *s = strrchr(dir, '/'); if (s && s != dir) { *s = 0; mkdir_p(dir); }
            int o = open(p, O_WRONLY | O_CREAT | O_TRUNC, mode);
            if (o < 0) { fprintf(stderr, "npk: cannot write %s\n", p); lseek(fd, dlen, 1); }
            else {
                for (unsigned left = dlen; left;) { unsigned c = left > sizeof buf ? (unsigned)sizeof buf : left; if (readn(fd, buf, c) < 0) break; if (write(o, buf, c) != (ssize_t)c) break; left -= c; }
                close(o); chmod(p, (mode_t)mode); fprintf(lf, "%s\n", p); done++;
            }
        }
        pos += 9 + plen + dlen;
    }
    fclose(lf); close(fd);
    printf("installed %s %s (%d files)%s%s\n", h.name, h.version, done, h.run[0] ? " - run: " : "", h.run);
    return 0;
}
static void sscanf_line(const char *s, char *out, size_t n) {
    size_t k = 0;
    while (s[k] && s[k] != '\n' && k + 1 < n) { out[k] = s[k]; k++; }
    out[k] = 0;
}
static void show(const char *path, const char *tag) {
    struct npkhdr h;
    if (npk_header(path, &h) < 0) return;
    printf("%-18s %-8s %-9s %s\n", h.name, h.version, tag, h.desc);
}
static int avail(void) {
    printf("%-18s %-8s %-9s %s\n", "PACKAGE", "VERSION", "STATE", "DESCRIPTION");
    for (int i = 0; dirs[i]; i++) {
        DIR *d = opendir(dirs[i]); if (!d) continue;
        struct dirent *e;
        while ((e = readdir(d))) {
            size_t n = strlen(e->d_name);
            if (n < 5 || strcmp(e->d_name + n - 4, ".npk")) continue;
            char p[300]; snprintf(p, sizeof p, "%s/%s", dirs[i], e->d_name);
            struct npkhdr h; if (npk_header(p, &h) < 0) continue;
            show(p, npk_installed(h.name) ? "installed" : "-");
        }
        closedir(d);
    }
    return 0;
}
static int list(void) {
    DIR *d = opendir(NPK_DB);
    printf("%-18s %-8s %s\n", "PACKAGE", "VERSION", "DESCRIPTION");
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t n = strlen(e->d_name);
        if (n < 6 || strcmp(e->d_name + n - 5, ".list")) continue;
        char p[300]; snprintf(p, sizeof p, NPK_DB "/%s", e->d_name);
        char *t = slurp(p); if (!t) continue;
        char *v = strstr(t, "version: "), *ds = strstr(t, "desc: ");
        char ver[24] = "", desc[160] = "";
        if (v) sscanf_line(v + 9, ver, sizeof ver);
        if (ds) sscanf_line(ds + 6, desc, sizeof desc);
        printf("%-18.*s %-8s %s\n", (int)(n - 5), e->d_name, ver, desc);
        free(t);
    }
    closedir(d);
    return 0;
}
int main(int argc, char **argv) {
    if (argc < 2) goto usage;
    if (!strcmp(argv[1], "avail")) return avail();
    if (!strcmp(argv[1], "list")) return list();
    int force = 0, i = 2;
    if (i < argc && !strcmp(argv[i], "-f")) { force = 1; i++; }
    if (i >= argc) goto usage;
    if (!strcmp(argv[1], "install")) { int rc = 0; for (; i < argc; i++) rc |= install(argv[i], force); return rc; }
    if (!strcmp(argv[1], "remove")) { int rc = 0; for (; i < argc; i++) rc |= remove_pkg(argv[i], 0); return rc; }
    if (!strcmp(argv[1], "info")) {
        char path[256]; struct npkhdr h;
        if (resolve(argv[i], path, sizeof path) < 0 || npk_header(path, &h) < 0) { fprintf(stderr, "npk: no such package: %s\n", argv[i]); return 1; }
        printf("Name:        %s\nVersion:     %s\nDescription: %s\nRun:         %s\nFile:        %s (%ld bytes)\nInstalled:   %s\n", h.name, h.version, h.desc, h.run[0] ? h.run : "-", path, h.size, npk_installed(h.name) ? "yes" : "no");
        return 0;
    }
    if (!strcmp(argv[1], "files")) {
        char lp[96]; snprintf(lp, sizeof lp, NPK_DB "/%s.list", argv[i]);
        char *l = slurp(lp); if (!l) { fprintf(stderr, "npk: %s is not installed\n", argv[i]); return 1; }
        char *b = strstr(l, "\n---\n"); puts(b ? b + 5 : l); return 0;
    }
usage:
    fprintf(stderr, "usage: npk avail | list | info PKG | install [-f] PKG... | remove PKG... | files PKG\n"
                    "  PKG is a package name (looked up in /usr/share/packages, /home/user, /tmp) or a .npk file\n");
    return 1;
}
