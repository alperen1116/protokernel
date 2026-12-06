/* diff FILE1 FILE2 : line differences (longest common subsequence, up to 1500 lines per file) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MAXL 1500
static char **rd(const char *p, int *n) {
    FILE *f = fopen(p, "r"); if (!f) { perror(p); exit(2); }
    char **v = malloc(MAXL * sizeof *v); char *l = 0; size_t c = 0; ssize_t len; *n = 0;
    while (*n < MAXL && (len = getline(&l, &c, f)) >= 0) { if (len && l[len - 1] == '\n') l[len - 1] = 0; v[(*n)++] = strdup(l); }
    free(l); fclose(f); return v;
}
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: diff FILE1 FILE2\n"); return 2; }
    int n, m; char **a = rd(argv[1], &n), **b = rd(argv[2], &m);
    unsigned short *t = calloc((size_t)(n + 1) * (m + 1), sizeof *t);
    if (!t) { fprintf(stderr, "diff: out of memory\n"); return 2; }
#define T(i, j) t[(size_t)(i) * (m + 1) + (j)]
    for (int i = n - 1; i >= 0; i--)
        for (int j = m - 1; j >= 0; j--)
            T(i, j) = !strcmp(a[i], b[j]) ? T(i + 1, j + 1) + 1 : (T(i + 1, j) > T(i, j + 1) ? T(i + 1, j) : T(i, j + 1));
    int i = 0, j = 0, diffs = 0, inblock = 0;
    while (i < n || j < m) {
        if (i < n && j < m && !strcmp(a[i], b[j])) { i++; j++; inblock = 0; continue; }
        if (!inblock) { printf("@@ -%d +%d @@\n", i + 1, j + 1); inblock = 1; }
        diffs = 1;
        if (j >= m || (i < n && T(i + 1, j) >= T(i, j + 1))) printf("-%s\n", a[i++]);
        else printf("+%s\n", b[j++]);
    }
    return diffs;
}
