/* dd [if=FILE] [of=FILE] [bs=N] [count=N] [skip=N] [seek=N] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
int main(int argc, char **argv) {
    const char *in = 0, *out = 0; long bs = 512, count = -1, skip = 0, seek = 0;
    for (int i = 1; i < argc; i++) {
        if (!strncmp(argv[i], "if=", 3)) in = argv[i] + 3; else if (!strncmp(argv[i], "of=", 3)) out = argv[i] + 3;
        else if (!strncmp(argv[i], "bs=", 3)) bs = atol(argv[i] + 3); else if (!strncmp(argv[i], "count=", 6)) count = atol(argv[i] + 6);
        else if (!strncmp(argv[i], "skip=", 5)) skip = atol(argv[i] + 5); else if (!strncmp(argv[i], "seek=", 5)) seek = atol(argv[i] + 5);
    }
    if (bs < 1 || bs > (1 << 20)) bs = 512;
    int fi = in ? open(in, O_RDONLY) : 0, fo = out ? open(out, O_WRONLY | O_CREAT | O_TRUNC, 0666) : 1;
    if (fi < 0) { perror(in); return 1; }
    if (fo < 0) { perror(out); return 1; }
    if (skip) lseek(fi, skip * bs, 0);
    if (seek) lseek(fo, seek * bs, 0);
    char *buf = malloc((size_t)bs); long full = 0, part = 0, bytes = 0; ssize_t n;
    while (count < 0 || full + part < count) {
        n = read(fi, buf, (size_t)bs);
        if (n <= 0) break;
        if (write(fo, buf, (size_t)n) != n) { perror("dd: write"); return 1; }
        bytes += n; if (n == bs) full++; else part++;
    }
    fprintf(stderr, "%ld+%ld records in\n%ld+%ld records out\n%ld bytes copied\n", full, part, full, part, bytes);
    return 0;
}
