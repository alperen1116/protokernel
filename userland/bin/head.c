/* head [-n N] [file...] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    int n = 10, i = 1, rc = 0;
    if (i + 1 < argc && !strcmp(argv[i], "-n")) { n = atoi(argv[i + 1]); i += 2; }
    else if (i < argc && argv[i][0] == '-' && argv[i][1] >= '0' && argv[i][1] <= '9') { n = atoi(argv[i] + 1); i++; }
    else if (i < argc && !strncmp(argv[i], "-n", 2) && argv[i][2]) { n = atoi(argv[i] + 2); i++; }
    int nf = argc - i;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); rc = 1; i++; continue; }
        if (nf > 1) printf("==> %s <==\n", argv[i]);
        char l[1024]; int c = 0;
        while (c < n && fgets(l, sizeof l, f)) { fputs(l, stdout); if (strchr(l, '\n')) c++; }
        if (nf) fclose(f);
        i++;
    } while (i < argc);
    return rc;
}
