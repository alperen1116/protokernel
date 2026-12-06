/* cmp FILE1 FILE2 */
#include <stdio.h>
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: cmp FILE1 FILE2\n"); return 2; }
    FILE *a = fopen(argv[1], "r"), *b = fopen(argv[2], "r");
    if (!a) { perror(argv[1]); return 2; }
    if (!b) { perror(argv[2]); return 2; }
    long off = 1, line = 1; int x, y;
    for (;;) {
        x = fgetc(a); y = fgetc(b);
        if (x == EOF && y == EOF) return 0;
        if (x == EOF || y == EOF) { printf("cmp: EOF on %s after byte %ld\n", x == EOF ? argv[1] : argv[2], off - 1); return 1; }
        if (x != y) { printf("%s %s differ: byte %ld, line %ld\n", argv[1], argv[2], off, line); return 1; }
        if (x == '\n') line++;
        off++;
    }
}
