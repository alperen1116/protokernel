#include <stdio.h>
#include <unistd.h>
int main(void) {
    struct { unsigned long nodes_used, nodes_max, bytes_used, mem_total, mem_free, ticks; } f;
    if (syscall(401, (long)&f, 0, 0, 0) < 0) return 1;
    printf("              total        used        free\n");
    printf("Mem:    %10lu K %8lu K %8lu K\n", f.mem_total >> 10, (f.mem_total - f.mem_free) >> 10, f.mem_free >> 10);
    return 0;
}
