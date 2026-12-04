#include <stdio.h>
#include <unistd.h>
int main(void) {
    struct { unsigned long nodes_used, nodes_max, bytes_used, mem_total, mem_free, ticks; } f;
    if (syscall(401, (long)&f, 0, 0, 0) < 0) return 1;
    printf("Filesystem   Nodes (used/max)   File data\n");
    printf("ramfs        %6lu / %-6lu    %lu bytes\n", f.nodes_used, f.nodes_max, f.bytes_used);
    return 0;
}
