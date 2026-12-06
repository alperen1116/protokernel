/* ls [-a] [-l] [-1] [path...] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <dirent.h>
#include <termios.h>
#include <sys/stat.h>
static int all, longf, one, color, width = 80;
static int cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void mode_str(unsigned m, char *s) {
    s[0] = S_ISDIR(m) ? 'd' : S_ISCHR(m) ? 'c' : S_ISFIFO(m) ? 'p' : '-';
    const char *r = "rwxrwxrwx";
    for (int i = 0; i < 9; i++) s[1 + i] = (m & (0400 >> i)) ? r[i] : '-';
    s[10] = 0;
}
static void show_name(const char *dir, const char *name, struct stat *st) {
    if (color && S_ISDIR(st->st_mode)) printf("\033[1;34m%s\033[0m", name);
    else if (color && S_ISCHR(st->st_mode)) printf("\033[1;33m%s\033[0m", name);
    else if (color && (st->st_mode & 0111)) printf("\033[1;32m%s\033[0m", name);
    else fputs(name, stdout);
    (void)dir;
}
static int list(const char *path, int header) {
    struct stat st;
    if (stat(path, &st) < 0) { fprintf(stderr, "ls: %s: %s\n", path, strerror(errno)); return 1; }
    char *names[512]; int n = 0;
    if (!S_ISDIR(st.st_mode)) names[n++] = strdup(path);
    else {
        DIR *d = opendir(path);
        if (!d) { fprintf(stderr, "ls: %s: %s\n", path, strerror(errno)); return 1; }
        struct dirent *e;
        while ((e = readdir(d)) && n < 512) {
            if (!all && e->d_name[0] == '.') continue;
            names[n++] = strdup(e->d_name);
        }
        closedir(d);
        qsort(names, (size_t)n, sizeof *names, cmp);
    }
    if (header && S_ISDIR(st.st_mode)) printf("%s:\n", path);
    int maxw = 0;
    for (int i = 0; i < n; i++) { int l = (int)strlen(names[i]); if (l > maxw) maxw = l; }
    int cols = (longf || one) ? 1 : width / (maxw + 2);
    if (cols < 1) cols = 1;
    int rows = (n + cols - 1) / cols;
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            int i = c * rows + r;
            if (i >= n) break;
            char full[256];
            if (S_ISDIR(st.st_mode)) snprintf(full, sizeof full, "%s/%s", path, names[i]); else snprintf(full, sizeof full, "%s", path);
            struct stat s2;
            if (stat(full, &s2) < 0) memset(&s2, 0, sizeof s2);
            if (longf) { char m[11]; mode_str(s2.st_mode, m); printf("%s %8ld ", m, s2.st_size); }
            show_name(path, names[i], &s2);
            if (!longf && !one && i + rows < n) printf("%*s", maxw - (int)strlen(names[i]) + 2, "");
        }
        putchar('\n');
    }
    for (int i = 0; i < n; i++) free(names[i]);
    return 0;
}
int main(int argc, char **argv) {
    int i = 1, rc = 0;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
        for (char *f = argv[i] + 1; *f; f++) { if (*f == 'a') all = 1; else if (*f == 'l') longf = 1; else if (*f == '1') one = 1; }
    if (isatty(1)) {
        color = 1;
        struct winsize ws;
        if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col) width = ws.ws_col;
    }
    if (i >= argc) return list(".", 0);
    int multi = argc - i > 1;
    for (; i < argc; i++) { rc |= list(argv[i], multi); if (multi && i + 1 < argc) putchar('\n'); }
    return rc;
}
