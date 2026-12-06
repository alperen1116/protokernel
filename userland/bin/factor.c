/* factor NUMBER... : prime factors */
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        unsigned long n = strtoul(argv[i], 0, 10), m = n;
        printf("%lu:", n);
        for (unsigned long p = 2; p * p <= m; p++) while (m % p == 0) { printf(" %lu", p); m /= p; }
        if (m > 1 || n < 2) printf(" %lu", m);
        putchar('\n');
    }
    return 0;
}
