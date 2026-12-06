/* tail [-n N] [file] : the last N lines (default 10) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    int n = 10, i = 1;
    if (i + 1 < argc && !strcmp(argv[i], "-n")) { n = atoi(argv[i + 1]); i += 2; }
    else if (i < argc && argv[i][0] == '-' && argv[i][1] >= '0' && argv[i][1] <= '9') { n = atoi(argv[i] + 1); i++; }
    else if (i < argc && !strncmp(argv[i], "-n", 2) && argv[i][2]) { n = atoi(argv[i] + 2); i++; }
    FILE *f = i < argc ? fopen(argv[i], "r") : stdin;
    if (!f) { perror(argv[i]); return 1; }
    char **ring = calloc((size_t)(n ? n : 1), sizeof *ring);
    char *line = NULL; size_t cap = 0; long total = 0;
    while (getline(&line, &cap, f) >= 0) {
        if (n) { free(ring[total % n]); ring[total % n] = strdup(line); }
        total++;
    }
    long start = total > n ? total - n : 0;
    for (long k = start; n && k < total; k++) fputs(ring[k % n], stdout);
    return 0;
}
