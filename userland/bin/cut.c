/* cut -d DELIM -f LIST | -c LIST [file...]   (LIST: N, N-M, N-, -M, comma separated) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int lo[32], hi[32], nr;
static void parse(char *s) {
    for (char *p = strtok(s, ","); p && nr < 32; p = strtok(NULL, ",")) {
        char *d = strchr(p, '-');
        if (!d) lo[nr] = hi[nr] = atoi(p);
        else { *d = 0; lo[nr] = *p ? atoi(p) : 1; hi[nr] = d[1] ? atoi(d + 1) : 1 << 30; }
        nr++;
    }
}
static int sel(int k) { for (int i = 0; i < nr; i++) if (k >= lo[i] && k <= hi[i]) return 1; return 0; }
int main(int argc, char **argv) {
    char delim = '\t'; int mode = 0, i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        char o = argv[i][1]; char *v = argv[i][2] ? argv[i] + 2 : (i + 1 < argc ? argv[++i] : "");
        if (o == 'd') delim = v[0]; else if (o == 'f') { mode = 'f'; parse(v); } else if (o == 'c') { mode = 'c'; parse(v); }
    }
    if (!mode) { fprintf(stderr, "usage: cut -d DELIM -f LIST | -c LIST [file...]\n"); return 1; }
    int nf = argc - i;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); i++; continue; }
        char *l = 0; size_t lc = 0; ssize_t n;
        while ((n = getline(&l, &lc, f)) >= 0) {
            if (n && l[n - 1] == '\n') l[--n] = 0;
            if (mode == 'c') { for (int k = 0; k < n; k++) if (sel(k + 1)) putchar(l[k]); putchar('\n'); continue; }
            if (!strchr(l, delim)) { puts(l); continue; }
            int fld = 1, first = 1; char *s = l;
            for (;;) {
                char *e = strchr(s, delim);
                if (sel(fld)) { if (!first) putchar(delim); first = 0; if (e) fwrite(s, 1, (size_t)(e - s), stdout); else fputs(s, stdout); }
                if (!e) break;
                s = e + 1; fld++;
            }
            putchar('\n');
        }
        free(l); if (nf) fclose(f); i++;
    } while (i < argc);
    return 0;
}
