/* strings [-n LEN] [file...] : printable runs of text in binary files */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    int i = 1, minl = 4;
    if (i + 1 < argc && !strcmp(argv[i], "-n")) { minl = atoi(argv[i + 1]); i += 2; }
    int nf = argc - i;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); i++; continue; }
        char buf[1024]; int len = 0, c;
        while ((c = fgetc(f)) != EOF) {
            if (c >= 32 && c < 127 || c == '\t') { if (len < 1023) buf[len++] = (char)c; }
            else { if (len >= minl) { buf[len] = 0; puts(buf); } len = 0; }
        }
        if (len >= minl) { buf[len] = 0; puts(buf); }
        if (nf) fclose(f);
        i++;
    } while (i < argc);
    return 0;
}
