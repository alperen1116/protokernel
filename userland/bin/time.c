/* time COMMAND [ARG...] : run a command and report how long it took */
#include <stdio.h>
#include <unistd.h>
#include <sys/wait.h>
struct finfo { unsigned long nodes_used, nodes_max, bytes_used, mem_total, mem_free, ticks; };
static unsigned long ticks(void) { struct finfo f = {0}; syscall(401, (long)&f, 0, 0, 0); return f.ticks; }
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: time COMMAND [ARG...]\n"); return 1; }
    unsigned long t0 = ticks();
    pid_t p = fork();
    if (p == 0) { execvp(argv[1], argv + 1); fprintf(stderr, "time: %s: not found\n", argv[1]); _exit(127); }
    int st = 0; waitpid(p, &st, 0);
    unsigned long ms = (ticks() - t0) * 10;
    fprintf(stderr, "\nreal\t%lu.%03lus\n", ms / 1000, ms % 1000);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}
