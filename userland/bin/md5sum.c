/* md5sum [file...] */
#include <stdio.h>
#include <string.h>
typedef unsigned u32;
static const u32 K[64] = {
0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391 };
static const int S[64] = { 7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22, 5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
                           4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23, 6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21 };
static u32 h[4];
static void block(const unsigned char *p) {
    u32 m[16]; for (int i = 0; i < 16; i++) m[i] = (u32)p[i * 4] | (u32)p[i * 4 + 1] << 8 | (u32)p[i * 4 + 2] << 16 | (u32)p[i * 4 + 3] << 24;
    u32 a = h[0], b = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 64; i++) {
        u32 f; int g;
        if (i < 16) { f = (b & c) | (~b & d); g = i; } else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; } else { f = c ^ (b | ~d); g = (7 * i) & 15; }
        f = f + a + K[i] + m[g]; a = d; d = c; c = b; b = b + ((f << S[i]) | (f >> (32 - S[i])));
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
}
int main(int argc, char **argv) {
    int i = 1, nf = argc - 1, rc = 0;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); rc = 1; i++; continue; }
        h[0] = 0x67452301; h[1] = 0xefcdab89; h[2] = 0x98badcfe; h[3] = 0x10325476;
        unsigned char buf[64]; unsigned long total = 0; size_t n;
        while ((n = fread(buf, 1, 64, f)) == 64) { block(buf); total += 64; }
        total += n; buf[n++] = 0x80;
        if (n > 56) { memset(buf + n, 0, 64 - n); block(buf); n = 0; }
        memset(buf + n, 0, 64 - n);
        unsigned long bits = total * 8; for (int k = 0; k < 8; k++) buf[56 + k] = (unsigned char)(bits >> (8 * k));
        block(buf);
        for (int k = 0; k < 16; k++) printf("%02x", (h[k / 4] >> (8 * (k % 4))) & 255);
        printf("  %s\n", nf ? argv[i] : "-");
        if (nf) fclose(f);
        i++;
    } while (i < argc);
    return rc;
}
