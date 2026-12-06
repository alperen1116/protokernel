/* nl [file...] : number lines */
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    int i = 1, nf = argc - 1; long n = 0;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); i++; continue; }
        char l[4096];
        while (fgets(l, sizeof l, f)) { if (l[0] == '\n') fputs("       ", stdout); else printf("%6ld\t", ++n); fputs(l, stdout); }
        if (nf) fclose(f);
        i++;
    } while (i < argc);
    return 0;
}
