/* rev [file...] : reverse every line */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    int i = 1, nf = argc - 1;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); i++; continue; }
        char *l = 0; size_t lc = 0; ssize_t n;
        while ((n = getline(&l, &lc, f)) >= 0) {
            if (n && l[n - 1] == '\n') n--;
            for (ssize_t k = n - 1; k >= 0; k--) putchar(l[k]);
            putchar('\n');
        }
        free(l); if (nf) fclose(f); i++;
    } while (i < argc);
    return 0;
}
