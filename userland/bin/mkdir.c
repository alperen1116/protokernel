/* mkdir [-p] dir... */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
int main(int argc, char **argv) {
    int p = 0, i = 1, rc = 0;
    if (i < argc && !strcmp(argv[i], "-p")) { p = 1; i++; }
    if (i >= argc) { fprintf(stderr, "usage: mkdir [-p] dir...\n"); return 1; }
    for (; i < argc; i++) {
        if (p) {
            char b[256]; strncpy(b, argv[i], sizeof b - 1); b[sizeof b - 1] = 0;
            for (char *s = b + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(b, 0755); *s = '/'; }
            if (mkdir(b, 0755) < 0 && errno != EEXIST) { perror(argv[i]); rc = 1; }
        } else if (mkdir(argv[i], 0755) < 0) { fprintf(stderr, "mkdir: %s: %s\n", argv[i], strerror(errno)); rc = 1; }
    }
    return rc;
}
