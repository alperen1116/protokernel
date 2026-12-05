/* halt : ask the kernel to halt */
#include <stdio.h>
#include <unistd.h>
int main(void) {
    printf("%s: shutting down...\n", "halt");
    sync();
    syscall(169, 0xFEE1DEAD, 0, 0xCDEF0123, 0);
    perror("halt");
    return 1;
}
