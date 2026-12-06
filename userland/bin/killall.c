/* killall [-SIGNAL] NAME... : send a signal (default TERM) to every process with that name */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
struct pinfo { int pid, ppid, pgid, state; char name[24]; };
int main(int argc, char **argv) {
    int i = 1, sig = SIGTERM, hit = 0;
    if (i < argc && argv[i][0] == '-' && argv[i][1]) { sig = atoi(argv[i] + 1); if (!sig) { fprintf(stderr, "killall: use a numeric signal, e.g. -9\n"); return 1; } i++; }
    if (i >= argc) { fprintf(stderr, "usage: killall [-SIGNAL] NAME...\n"); return 1; }
    struct pinfo p;
    for (; i < argc; i++) {
        int found = 0;
        for (long k = 0; k < 64; k++) {
            if (syscall(400, k, (long)&p, 0, 0) != 1 || p.pid <= 1 || p.pid == getpid() || strcmp(p.name, argv[i])) continue;
            if (kill(p.pid, sig) == 0) found = 1;
        }
        if (!found) fprintf(stderr, "killall: %s: no process found\n", argv[i]); else hit = 1;
    }
    return !hit;
}
