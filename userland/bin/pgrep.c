/* pgrep NAME : print the PIDs of processes whose name contains NAME */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
struct pinfo { int pid, ppid, pgid, state; char name[24]; };
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: pgrep NAME\n"); return 2; }
    int found = 0; struct pinfo p;
    for (long k = 0; k < 64; k++)
        if (syscall(400, k, (long)&p, 0, 0) == 1 && p.pid != getpid() && strstr(p.name, argv[1])) { printf("%d\n", p.pid); found = 1; }
    return !found;
}
