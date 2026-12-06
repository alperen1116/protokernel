/* comm [-1] [-2] [-3] FILE1 FILE2 : compare two sorted files line by line */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static char *rd(FILE *f) { char *l = 0; size_t c = 0; ssize_t n = getline(&l, &c, f); if (n < 0) { free(l); return 0; } if (n && l[n - 1] == '\n') l[n - 1] = 0; return l; }
int main(int argc, char **argv) {
    int i = 1, s1 = 0, s2 = 0, s3 = 0;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
        for (char *p = argv[i] + 1; *p; p++) { if (*p == '1') s1 = 1; else if (*p == '2') s2 = 1; else if (*p == '3') s3 = 1; }
    if (i + 1 >= argc) { fprintf(stderr, "usage: comm [-123] FILE1 FILE2\n"); return 1; }
    FILE *a = fopen(argv[i], "r"), *b = fopen(argv[i + 1], "r");
    if (!a) { perror(argv[i]); return 1; }
    if (!b) { perror(argv[i + 1]); return 1; }
    char *x = rd(a), *y = rd(b);
    while (x || y) {
        int c = !x ? 1 : !y ? -1 : strcmp(x, y);
        if (c < 0) { if (!s1) puts(x); free(x); x = rd(a); }
        else if (c > 0) { if (!s2) { if (!s1) putchar('\t'); puts(y); } free(y); y = rd(b); }
        else { if (!s3) { if (!s1) putchar('\t'); if (!s2) putchar('\t'); puts(x); } free(x); free(y); x = rd(a); y = rd(b); }
    }
    return 0;
}
