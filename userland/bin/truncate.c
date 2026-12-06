/* truncate -s SIZE FILE... */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
int main(int argc, char **argv) {
    if (argc < 4 || strcmp(argv[1], "-s")) { fprintf(stderr, "usage: truncate -s SIZE FILE...\n"); return 1; }
    long sz = atol(argv[2]); int rc = 0;
    for (int i = 3; i < argc; i++) {
        int fd = open(argv[i], O_WRONLY | O_CREAT, 0666);
        if (fd < 0 || ftruncate(fd, sz) < 0) { perror(argv[i]); rc = 1; }
        if (fd >= 0) close(fd);
    }
    return rc;
}
