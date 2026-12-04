/* grep [-i] [-v] [-n] [-c] pattern [file...]   (plain substring match) */
#include <stdio.h>
#include <string.h>
#include <ctype.h>
static int ci;
static int match(const char *l, const char *p) {
    if (!ci) return strstr(l, p) != NULL;
    size_t pl = strlen(p);
    for (; *l; l++) { size_t k = 0; while (k < pl && l[k] && tolower((unsigned char)l[k]) == tolower((unsigned char)p[k])) k++; if (k == pl) return 1; }
    return pl == 0;
}
int main(int argc, char **argv) {
    int i = 1, inv = 0, num = 0, cnt = 0;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
        for (char *p = argv[i] + 1; *p; p++) { if (*p == 'i') ci = 1; else if (*p == 'v') inv = 1; else if (*p == 'n') num = 1; else if (*p == 'c') cnt = 1; }
    if (i >= argc) { fprintf(stderr, "usage: grep [-ivnc] pattern [file...]\n"); return 2; }
    const char *pat = argv[i++];
    int nf = argc - i, found = 0;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); i++; continue; }
        char l[2048]; long ln = 0, c = 0;
        while (fgets(l, sizeof l, f)) {
            ln++;
            if (match(l, pat) == !inv) {
                found = 1; c++;
                if (!cnt) { if (nf > 1) printf("%s:", argv[i]); if (num) printf("%ld:", ln); fputs(l, stdout); if (!strchr(l, '\n')) putchar('\n'); }
            }
        }
        if (cnt) { if (nf > 1) printf("%s:", argv[i]); printf("%ld\n", c); }
        if (nf) fclose(f);
        i++;
    } while (i < argc);
    return found ? 0 : 1;
}
