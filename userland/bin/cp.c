/* cp [-r] src... dest */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
static int rc;
static int copy_file(const char *s, const char *d, unsigned mode) {
    int in = open(s, O_RDONLY);
    if (in < 0) { fprintf(stderr, "cp: %s: %s\n", s, strerror(errno)); return -1; }
    int out = open(d, O_WRONLY | O_CREAT | O_TRUNC, mode & 0777);
    if (out < 0) { fprintf(stderr, "cp: %s: %s\n", d, strerror(errno)); close(in); return -1; }
    char b[2048]; ssize_t n;
    while ((n = read(in, b, sizeof b)) > 0) if (write(out, b, (size_t)n) != n) { n = -1; break; }
    close(in); close(out);
    return n < 0 ? -1 : 0;
}
static void copy(const char *s, const char *d, int rec) {
    struct stat st;
    if (stat(s, &st) < 0) { fprintf(stderr, "cp: %s: %s\n", s, strerror(errno)); rc = 1; return; }
    if (S_ISDIR(st.st_mode)) {
        if (!rec) { fprintf(stderr, "cp: %s: is a directory (use -r)\n", s); rc = 1; return; }
        if (mkdir(d, st.st_mode & 0777) < 0 && errno != EEXIST) { fprintf(stderr, "cp: %s: %s\n", d, strerror(errno)); rc = 1; return; }
        DIR *dr = opendir(s); if (!dr) { rc = 1; return; }
        char *names[256]; int n = 0; struct dirent *e;
        while ((e = readdir(dr)) && n < 256) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names[n++] = strdup(e->d_name);
        closedir(dr);
        for (int i = 0; i < n; i++) {
            char a[256], b[256];
            snprintf(a, sizeof a, "%s/%s", s, names[i]); snprintf(b, sizeof b, "%s/%s", d, names[i]);
            copy(a, b, rec); free(names[i]);
        }
    } else if (copy_file(s, d, st.st_mode) < 0) rc = 1;
}
int main(int argc, char **argv) {
    int rec = 0, i = 1;
    if (i < argc && (!strcmp(argv[i], "-r") || !strcmp(argv[i], "-R"))) { rec = 1; i++; }
    if (argc - i < 2) { fprintf(stderr, "usage: cp [-r] src... dest\n"); return 1; }
    const char *dest = argv[argc - 1];
    struct stat st;
    int dest_dir = stat(dest, &st) == 0 && S_ISDIR(st.st_mode);
    if (argc - i > 2 && !dest_dir) { fprintf(stderr, "cp: target '%s' is not a directory\n", dest); return 1; }
    for (; i < argc - 1; i++) {
        char t[256];
        if (dest_dir) { const char *b = strrchr(argv[i], '/'); snprintf(t, sizeof t, "%s/%s", dest, b ? b + 1 : argv[i]); }
        else snprintf(t, sizeof t, "%s", dest);
        copy(argv[i], t, rec);
    }
    return rc;
}
