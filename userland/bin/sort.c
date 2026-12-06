/* sort [-r] [-n] [-u] [file...] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int rev, num;
static int cmp(const void *a, const void *b) {
    const char *x = *(char *const *)a, *y = *(char *const *)b;
    int r;
    if (num) { long p = strtol(x, 0, 10), q = strtol(y, 0, 10); r = p < q ? -1 : p > q; }
    else r = strcmp(x, y);
    return rev ? -r : r;
}
int main(int argc, char **argv) {
    int i = 1, uniq = 0;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
        for (char *p = argv[i] + 1; *p; p++) { if (*p == 'r') rev = 1; else if (*p == 'n') num = 1; else if (*p == 'u') uniq = 1; }
    char **v = 0; long n = 0, cap = 0;
    int nf = argc - i;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); i++; continue; }
        char *l = 0; size_t lc = 0; ssize_t len;
        while ((len = getline(&l, &lc, f)) >= 0) {
            if (len && l[len - 1] == '\n') l[len - 1] = 0;
            if (n == cap) { cap = cap ? cap * 2 : 256; v = realloc(v, cap * sizeof *v); }
            v[n++] = strdup(l);
        }
        free(l);
        if (nf) fclose(f);
        i++;
    } while (i < argc);
    qsort(v, (size_t)n, sizeof *v, cmp);
    for (long k = 0; k < n; k++) if (!uniq || k == 0 || cmp(&v[k], &v[k - 1])) puts(v[k]);
    return 0;
}
