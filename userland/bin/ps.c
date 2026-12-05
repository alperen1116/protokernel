#include <stdio.h>
#include <unistd.h>
struct pinfo { int pid, ppid, pgid, state; char name[24]; };
int main(void) {
    static const char *st[] = { "?", "R", "S", "Z" };
    printf("  PID  PPID  PGID S COMMAND\n");
    struct pinfo p;
    for (long i = 0; i < 64; i++) {
        if (syscall(400, i, (long)&p, 0, 0) != 1) continue;
        printf("%5d %5d %5d %s %s\n", p.pid, p.ppid, p.pgid, st[p.state & 3], p.name);
    }
    return 0;
}
