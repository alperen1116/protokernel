/* dmesg : print the kernel message buffer (/dev/kmsg) */
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
int main(void) {
    int fd = open("/dev/kmsg", O_RDONLY);
    if (fd < 0) { perror("/dev/kmsg"); return 1; }
    char b[1024]; ssize_t n;
    while ((n = read(fd, b, sizeof b)) > 0) write(1, b, (size_t)n);
    return 0;
}
