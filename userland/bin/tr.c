/* tr [-d] [-s] SET1 [SET2]   (ranges a-z, escapes \n \t \\) */
#include <stdio.h>
#include <string.h>
static int expand(const char *s, unsigned char *out) {
    int n = 0;
    for (; *s && n < 255; s++) {
        int c = (unsigned char)*s;
        if (c == '\\' && s[1]) { s++; c = *s == 'n' ? '\n' : *s == 't' ? '\t' : *s == 'r' ? '\r' : (unsigned char)*s; }
        if (s[1] == '-' && s[2]) { int e = (unsigned char)s[2]; for (int k = c; k <= e && n < 255; k++) out[n++] = (unsigned char)k; s += 2; }
        else out[n++] = (unsigned char)c;
    }
    return n;
}
int main(int argc, char **argv) {
    int del = 0, sq = 0, i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
        for (char *p = argv[i] + 1; *p; p++) { if (*p == 'd') del = 1; else if (*p == 's') sq = 1; }
    if (i >= argc || (!del && !sq && i + 1 >= argc)) { fprintf(stderr, "usage: tr [-d] [-s] SET1 [SET2]\n"); return 1; }
    unsigned char s1[256], s2[256]; int n1 = expand(argv[i], s1), n2 = i + 1 < argc ? expand(argv[i + 1], s2) : 0;
    int map[256], in1[256] = {0};
    for (int k = 0; k < 256; k++) map[k] = k;
    for (int k = 0; k < n1; k++) { in1[s1[k]] = 1; if (n2) map[s1[k]] = s2[k < n2 ? k : n2 - 1]; }
    int c, last = -1;
    while ((c = getchar()) != EOF) {
        if (del && in1[c]) continue;
        int o = del ? c : map[c];
        if (sq && o == last && (n2 ? in1[c] : in1[c])) continue;
        putchar(o); last = o;
    }
    return 0;
}
