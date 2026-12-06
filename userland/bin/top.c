/* top : live process and memory view, refreshes every 2 seconds (Ctrl+C quits) */
#include <stdio.h>
#include <unistd.h>
struct pinfo { int pid, ppid, pgid, state; char name[24]; };
struct finfo { unsigned long nodes_used, nodes_max, bytes_used, mem_total, mem_free, ticks; };
int main(void) {
    static const char *st[] = { "?", "R", "S", "Z" };
    int tty = isatty(1);
    for (;;) {
        long si[14] = {0}; struct finfo f = {0};
        syscall(99, (long)si, 0, 0, 0); syscall(401, (long)&f, 0, 0, 0);
        long up = si[0];
        if (tty) fputs("\033[H\033[2J", stdout);
        printf("\033[1;36mtop\033[0m - up %ld:%02ld:%02ld, %d processes\n", up / 3600, up / 60 % 60, up % 60, ((unsigned short *)si)[40]);
        unsigned long tot = f.mem_total >> 10, used = (f.mem_total - f.mem_free) >> 10;
        printf("Mem: %lu KB total, %lu KB used, %lu KB free", tot, used, f.mem_free >> 10);
        int w = 20, fill = tot ? (int)(used * w / tot) : 0;
        fputs("  [", stdout); for (int k = 0; k < w; k++) putchar(k < fill ? '#' : '.'); puts("]");
        printf("Files: %lu nodes, %lu KB\n\n\033[7m  PID  PPID  PGID S COMMAND                \033[0m\n", f.nodes_used, f.bytes_used >> 10);
        struct pinfo p;
        for (long i = 0; i < 64; i++) if (syscall(400, i, (long)&p, 0, 0) == 1) printf("%5d %5d %5d %s %s\n", p.pid, p.ppid, p.pgid, st[p.state & 3], p.name);
        fflush(stdout);
        if (!tty) return 0;
        sleep(2);
    }
}
