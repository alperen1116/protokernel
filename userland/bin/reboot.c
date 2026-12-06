/* reboot : ask the kernel to reboot */
#include <stdio.h>
#include <unistd.h>
int main(void) {
    printf("%s: shutting down...\n", "reboot");
    sync();
    syscall(169, 0xFEE1DEAD, 0, 0x01234567, 0);
    perror("reboot");
    return 1;
}
