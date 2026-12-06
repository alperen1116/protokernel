/* seq [FIRST [INCREMENT]] LAST */
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    long a = 1, s = 1, b;
    if (argc < 2 || argc > 4) { fprintf(stderr, "usage: seq [FIRST [INCREMENT]] LAST\n"); return 1; }
    if (argc == 2) b = atol(argv[1]);
    else if (argc == 3) { a = atol(argv[1]); b = atol(argv[2]); }
    else { a = atol(argv[1]); s = atol(argv[2]); b = atol(argv[3]); }
    if (!s) { fprintf(stderr, "seq: increment must not be 0\n"); return 1; }
    for (long i = a; s > 0 ? i <= b : i >= b; i += s) printf("%ld\n", i);
    return 0;
}
