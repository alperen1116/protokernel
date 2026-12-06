/* dirname PATH */
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: dirname PATH\n"); return 1; }
    char *p = argv[1];
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') p[--n] = 0;
    char *s = strrchr(p, '/');
    if (!s) { puts("."); return 0; }
    while (s > p && s[-1] == '/') s--;
    if (s == p) { puts("/"); return 0; }
    *s = 0;
    puts(p);
    return 0;
}
