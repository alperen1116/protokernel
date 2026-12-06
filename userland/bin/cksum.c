/* cksum [file...] : POSIX CRC checksum and byte count */
#include <stdio.h>
static unsigned tab[256];
int main(int argc, char **argv) {
    for (unsigned i = 0; i < 256; i++) { unsigned c = i << 24; for (int k = 0; k < 8; k++) c = c & 0x80000000u ? (c << 1) ^ 0x04C11DB7u : c << 1; tab[i] = c; }
    int i = 1, nf = argc - 1;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); i++; continue; }
        unsigned crc = 0; unsigned long len = 0; int c;
        while ((c = fgetc(f)) != EOF) { crc = (crc << 8) ^ tab[(crc >> 24 ^ (unsigned)c) & 255]; len++; }
        for (unsigned long n = len; n; n >>= 8) crc = (crc << 8) ^ tab[(crc >> 24 ^ (unsigned)(n & 255)) & 255];
        printf("%u %lu%s%s\n", ~crc, len, nf ? " " : "", nf ? argv[i] : "");
        if (nf) fclose(f);
        i++;
    } while (i < argc);
    return 0;
}
