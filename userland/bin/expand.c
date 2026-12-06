/* expand [-t N] [file...] : tabs to spaces */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    int i = 1, t = 8;
    if (i + 1 < argc && !strcmp(argv[i], "-t")) { t = atoi(argv[i + 1]); i += 2; }
    if (t < 1) t = 8;
    int nf = argc - i;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); i++; continue; }
        int c, col = 0;
        while ((c = fgetc(f)) != EOF) {
            if (c == '\t') { do { putchar(' '); col++; } while (col % t); }
            else { putchar(c); col = c == '\n' ? 0 : col + 1; }
        }
        if (nf) fclose(f);
        i++;
    } while (i < argc);
    return 0;
}
