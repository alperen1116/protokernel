/* paste [-d DELIM] [-s] file... : merge lines of files side by side */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    int i = 1, serial = 0; char d = '\t';
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        if (argv[i][1] == 'd') { d = argv[i][2] ? argv[i][2] : (i + 1 < argc ? argv[++i][0] : '\t'); }
        else if (argv[i][1] == 's') serial = 1;
    }
    int nf = argc - i;
    static char *dash[] = { "-" };
    char **fa = argv + i;
    if (nf < 1) { fa = dash; nf = 1; i = 0; }
    FILE *fs[16]; if (nf > 16) nf = 16;
    for (int k = 0; k < nf; k++) { fs[k] = !strcmp(fa[k], "-") ? stdin : fopen(fa[k], "r"); if (!fs[k]) { perror(fa[k]); return 1; } }
    char *l = 0; size_t lc = 0; ssize_t n;
    if (serial) {
        for (int k = 0; k < nf; k++) { int first = 1; while ((n = getline(&l, &lc, fs[k])) >= 0) { if (n && l[n - 1] == '\n') l[n - 1] = 0; if (!first) putchar(d); first = 0; fputs(l, stdout); } putchar('\n'); }
        return 0;
    }
    for (;;) {
        int any = 0;
        for (int k = 0; k < nf; k++) {
            n = fs[k] ? getline(&l, &lc, fs[k]) : -1;
            if (n < 0) { fs[k] = 0; l[0] = 0; n = 0; } else any = 1;
            if (n && l[n - 1] == '\n') l[n - 1] = 0;
            if (k) putchar(d);
            if (n >= 0 && l) fputs(l, stdout);
        }
        putchar('\n');
        if (!any) break;
    }
    return 0;
}
