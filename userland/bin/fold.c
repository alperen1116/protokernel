/* fold [-w WIDTH] [file...] : wrap long lines */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    int i = 1, w = 80;
    if (i + 1 < argc && !strcmp(argv[i], "-w")) { w = atoi(argv[i + 1]); i += 2; }
    if (w < 1) w = 80;
    int nf = argc - i;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); i++; continue; }
        int c, col = 0;
        while ((c = fgetc(f)) != EOF) {
            if (c == '\n') { putchar(c); col = 0; continue; }
            if (col == w) { putchar('\n'); col = 0; }
            putchar(c); col++;
        }
        if (nf) fclose(f);
        i++;
    } while (i < argc);
    return 0;
}
