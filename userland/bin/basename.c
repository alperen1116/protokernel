/* basename PATH [SUFFIX] */
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: basename PATH [SUFFIX]\n"); return 1; }
    char *p = argv[1];
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') p[--n] = 0;
    char *b = strrchr(p, '/');
    b = (b && n > 1) ? b + 1 : p;
    if (argc > 2) { size_t bl = strlen(b), sl = strlen(argv[2]); if (bl > sl && !strcmp(b + bl - sl, argv[2])) b[bl - sl] = 0; }
    puts(b);
    return 0;
}
