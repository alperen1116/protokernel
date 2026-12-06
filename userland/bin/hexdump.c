/* hexdump [-C] [file] : canonical hex + ASCII dump */
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    int i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1]) i++;
    FILE *f = i < argc ? fopen(argv[i], "r") : stdin;
    if (!f) { perror(argv[i]); return 1; }
    unsigned char b[16]; size_t n; unsigned long off = 0;
    while ((n = fread(b, 1, 16, f)) > 0) {
        printf("%08lx  ", off);
        for (int k = 0; k < 16; k++) { if (k < (int)n) printf("%02x ", b[k]); else printf("   "); if (k == 7) putchar(' '); }
        printf(" |");
        for (size_t k = 0; k < n; k++) putchar(b[k] >= 32 && b[k] < 127 ? b[k] : '.');
        puts("|");
        off += n;
    }
    printf("%08lx\n", off);
    return 0;
}
