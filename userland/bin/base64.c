/* base64 [-d] [file] */
#include <stdio.h>
#include <string.h>
static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
int main(int argc, char **argv) {
    int dec = 0, i = 1;
    if (i < argc && !strcmp(argv[i], "-d")) { dec = 1; i++; }
    FILE *f = i < argc ? fopen(argv[i], "r") : stdin;
    if (!f) { perror(argv[i]); return 1; }
    int c, col = 0;
    if (!dec) {
        unsigned char b[3]; size_t n;
        while ((n = fread(b, 1, 3, f)) > 0) {
            unsigned v = (unsigned)b[0] << 16 | (n > 1 ? (unsigned)b[1] << 8 : 0) | (n > 2 ? b[2] : 0);
            putchar(T[v >> 18 & 63]); putchar(T[v >> 12 & 63]); putchar(n > 1 ? T[v >> 6 & 63] : '='); putchar(n > 2 ? T[v & 63] : '=');
            if ((col += 4) >= 76) { putchar('\n'); col = 0; }
        }
        if (col) putchar('\n');
        return 0;
    }
    unsigned acc = 0; int bits = 0;
    while ((c = fgetc(f)) != EOF) {
        const char *p = c == '=' ? 0 : strchr(T, c);
        if (!p || !c) continue;
        acc = acc << 6 | (unsigned)(p - T); bits += 6;
        if (bits >= 8) { bits -= 8; putchar((acc >> bits) & 255); }
    }
    return 0;
}
