/* tee [-a] file : copy stdin to stdout and to file */
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    int i = 1; const char *mode = "w";
    if (i < argc && !strcmp(argv[i], "-a")) { mode = "a"; i++; }
    FILE *f = i < argc ? fopen(argv[i], mode) : NULL;
    if (i < argc && !f) { perror(argv[i]); return 1; }
    int c;
    while ((c = getchar()) != EOF) { putchar(c); if (f) fputc(c, f); }
    if (f) fclose(f);
    return 0;
}
