#include <stdio.h>
#include <stdlib.h>
extern char **environ;
int main(int argc, char **argv) {
    if (argc < 2) { for (char **e = environ; e && *e; e++) puts(*e); return 0; }
    int rc = 0;
    for (int i = 1; i < argc; i++) { char *v = getenv(argv[i]); if (v) puts(v); else rc = 1; }
    return rc;
}
