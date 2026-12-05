/* wc [-l] [-w] [-c] [file...] */
#include <stdio.h>
#include <string.h>
#include <ctype.h>
int main(int argc, char **argv) {
    int i = 1, fl = 0, fw = 0, fc = 0;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
        for (char *p = argv[i] + 1; *p; p++) { if (*p == 'l') fl = 1; else if (*p == 'w') fw = 1; else if (*p == 'c') fc = 1; }
    if (!fl && !fw && !fc) fl = fw = fc = 1;
    long tl = 0, tw = 0, tc = 0; int nf = argc - i, rc = 0;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); rc = 1; i++; continue; }
        long l = 0, w = 0, c = 0; int in = 0, ch;
        while ((ch = fgetc(f)) != EOF) { c++; if (ch == '\n') l++; if (isspace(ch)) in = 0; else if (!in) { in = 1; w++; } }
        if (fl) printf("%7ld ", l);
        if (fw) printf("%7ld ", w);
        if (fc) printf("%7ld ", c);
        if (nf) { printf("%s", argv[i]); fclose(f); }
        putchar('\n');
        tl += l; tw += w; tc += c; i++;
    } while (i < argc);
    if (nf > 1) { if (fl) printf("%7ld ", tl); if (fw) printf("%7ld ", tw); if (fc) printf("%7ld ", tc); puts("total"); }
    return rc;
}
