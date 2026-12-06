/* rm [-r] [-f] path... */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
static int force, rc;
static void rmtree(const char *p, int rec) {
    struct stat st;
    if (stat(p, &st) < 0) { if (!force) { fprintf(stderr, "rm: %s: %s\n", p, strerror(errno)); rc = 1; } return; }
    if (S_ISDIR(st.st_mode)) {
        if (!rec) { fprintf(stderr, "rm: %s: is a directory (use -r)\n", p); rc = 1; return; }
        DIR *d = opendir(p);
        if (d) {
            char *names[256]; int n = 0; struct dirent *e;
            while ((e = readdir(d)) && n < 256) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names[n++] = strdup(e->d_name);
            closedir(d);
            for (int i = 0; i < n; i++) {
                char path[256]; snprintf(path, sizeof path, "%s/%s", p, names[i]);
                rmtree(path, rec); free(names[i]);
            }
        }
        if (rmdir(p) < 0) { fprintf(stderr, "rm: %s: %s\n", p, strerror(errno)); rc = 1; }
    } else if (unlink(p) < 0) { fprintf(stderr, "rm: %s: %s\n", p, strerror(errno)); rc = 1; }
}
int main(int argc, char **argv) {
    int rec = 0, i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
        for (char *f = argv[i] + 1; *f; f++) { if (*f == 'r' || *f == 'R') rec = 1; else if (*f == 'f') force = 1; }
    if (i >= argc) { fprintf(stderr, "usage: rm [-rf] path...\n"); return 1; }
    for (; i < argc; i++) rmtree(argv[i], rec);
    return rc;
}
