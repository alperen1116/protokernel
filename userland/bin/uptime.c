#include <stdio.h>
#include <unistd.h>
int main(void) {
    long si[14] = {0};
    if (syscall(99, (long)si, 0, 0, 0) < 0) return 1;
    long up = si[0], procs = ((unsigned short *)si)[40];
    printf("up %ld:%02ld:%02ld, %ld processes\n", up / 3600, up / 60 % 60, up % 60, procs);
    return 0;
}
