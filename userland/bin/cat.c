/* cat [file...]   ('-' or no file reads standard input) */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
static int dump(int fd, const char *name) {
    char b[2048]; ssize_t n;
    while ((n = read(fd, b, sizeof b)) > 0) {
        ssize_t o = 0;
        while (o < n) { ssize_t w = write(1, b + o, (size_t)(n - o)); if (w < 0) return 1; o += w; }
    }
    if (n < 0) { fprintf(stderr, "cat: %s: read error\n", name); return 1; }
    return 0;
}
int main(int argc, char **argv) {
    int rc = 0;
    if (argc < 2) return dump(0, "stdin");
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-")) { rc |= dump(0, "stdin"); continue; }
        int fd = open(argv[i], O_RDONLY);
        if (fd < 0) { perror(argv[i]); rc = 1; continue; }
        rc |= dump(fd, argv[i]);
        close(fd);
    }
    return rc;
}
