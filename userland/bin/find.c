/* find [PATH...] [-name PATTERN] [-type f|d] [-maxdepth N] [-print] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
int fnmatch(const char *, const char *, int);
static const char *pat; static int type, maxd = 64;
static void visit(const char *path, int depth) {
    struct stat st;
    if (stat(path, &st) < 0) { perror(path); return; }
    int isdir = S_ISDIR(st.st_mode);
    const char *base = strrchr(path, '/'); base = base && base[1] ? base + 1 : path;
    int ok = 1;
    if (pat && fnmatch(pat, base, 0)) ok = 0;
    if (type == 'f' && !S_ISREG(st.st_mode)) ok = 0;
    if (type == 'd' && !isdir) ok = 0;
    if (ok) puts(path);
    if (!isdir || depth >= maxd) return;
    DIR *d = opendir(path);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char sub[1024];
        snprintf(sub, sizeof sub, "%s%s%s", path, strcmp(path, "/") && path[strlen(path) - 1] != '/' ? "/" : "", e->d_name);
        visit(sub, depth + 1);
    }
    closedir(d);
}
int main(int argc, char **argv) {
    int i = 1, np = 0; const char *roots[32];
    for (; i < argc && argv[i][0] != '-' && np < 32; i++) roots[np++] = argv[i];
    for (; i < argc; i++) {
        if (!strcmp(argv[i], "-name") && i + 1 < argc) pat = argv[++i];
        else if (!strcmp(argv[i], "-type") && i + 1 < argc) type = argv[++i][0];
        else if (!strcmp(argv[i], "-maxdepth") && i + 1 < argc) maxd = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-print")) {}
        else { fprintf(stderr, "find: unknown option %s\n", argv[i]); return 1; }
    }
    if (!np) roots[np++] = ".";
    for (int k = 0; k < np; k++) visit(roots[k], 0);
    return 0;
}
