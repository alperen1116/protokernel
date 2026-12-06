/* poweroff : ask the kernel to poweroff */
#include <stdio.h>
#include <unistd.h>
int main(void) {
    printf("%s: shutting down...\n", "poweroff");
    sync();
    syscall(169, 0xFEE1DEAD, 0, 0x4321FEDC, 0);
    perror("poweroff");
    return 1;
}
