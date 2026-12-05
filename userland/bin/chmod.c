/* chmod OCTAL file... */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: chmod OCTAL-MODE file...\n"); return 1; }
    char *end; long m = strtol(argv[1], &end, 8);
    if (*end) { fprintf(stderr, "chmod: only octal modes are supported\n"); return 1; }
    int rc = 0;
    for (int i = 2; i < argc; i++) if (chmod(argv[i], (mode_t)m) < 0) { fprintf(stderr, "chmod: %s: %s\n", argv[i], strerror(errno)); rc = 1; }
    return rc;
}
