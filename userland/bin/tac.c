/* tac [file...] : last line first */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    int i = 1, nf = argc - 1;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); i++; continue; }
        char **v = 0; long n = 0, cap = 0; char *l = 0; size_t lc = 0; ssize_t len;
        while ((len = getline(&l, &lc, f)) >= 0) {
            if (n == cap) { cap = cap ? cap * 2 : 128; v = realloc(v, cap * sizeof *v); }
            v[n++] = strdup(l);
        }
        for (long k = n - 1; k >= 0; k--) { fputs(v[k], stdout); if (!strchr(v[k], '\n')) putchar('\n'); free(v[k]); }
        free(v); free(l); if (nf) fclose(f); i++;
    } while (i < argc);
    return 0;
}
