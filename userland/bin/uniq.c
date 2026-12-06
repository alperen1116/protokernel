/* uniq [-c] [-d] [-u] [file] : collapse adjacent duplicate lines */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    int i = 1, cnt = 0, dup = 0, only = 0;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
        for (char *p = argv[i] + 1; *p; p++) { if (*p == 'c') cnt = 1; else if (*p == 'd') dup = 1; else if (*p == 'u') only = 1; }
    FILE *f = i < argc ? fopen(argv[i], "r") : stdin;
    if (!f) { perror(argv[i]); return 1; }
    char *l = 0, *prev = 0; size_t lc = 0; ssize_t n; long c = 0;
#define FLUSH() if (prev && (!dup || c > 1) && (!only || c == 1)) { if (cnt) printf("%7ld ", c); puts(prev); }
    while ((n = getline(&l, &lc, f)) >= 0) {
        if (n && l[n - 1] == '\n') l[n - 1] = 0;
        if (prev && !strcmp(prev, l)) { c++; continue; }
        FLUSH();
        free(prev); prev = strdup(l); c = 1;
    }
    FLUSH();
    return 0;
}
