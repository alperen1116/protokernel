/* xargs [-n N] COMMAND [ARG...] : run COMMAND with arguments read from standard input */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
static int run(char **av) {
    pid_t p = fork();
    if (p == 0) { execvp(av[0], av); fprintf(stderr, "xargs: %s: not found\n", av[0]); _exit(127); }
    int st = 0; waitpid(p, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}
int main(int argc, char **argv) {
    int i = 1, per = 0;
    if (i + 1 < argc && !strcmp(argv[i], "-n")) { per = atoi(argv[i + 1]); i += 2; }
    else if (i < argc && !strncmp(argv[i], "-n", 2) && argv[i][2]) { per = atoi(argv[i] + 2); i++; }
    char *base[64]; int nb = 0;
    if (i >= argc) base[nb++] = "echo"; else for (; i < argc && nb < 60; i++) base[nb++] = argv[i];
    char *av[512]; int na = nb, rc = 0, c;
    memcpy(av, base, (size_t)nb * sizeof *base);
    char tok[1024]; int tl = 0, q = 0;
    for (;;) {
        c = getchar();
        int end = c == EOF;
        if (!end && q) { if (c == q) q = 0; else if (tl < 1023) tok[tl++] = (char)c; continue; }
        if (!end && (c == '"' || c == '\'')) { q = c; continue; }
        if (end || c == ' ' || c == '\n' || c == '\t') {
            if (tl) { tok[tl] = 0; av[na++] = strdup(tok); tl = 0; }
            if (na >= 500 || (per && na - nb >= per) || (end && na > nb)) {
                av[na] = 0; if (run(av)) rc = 123;
                for (int k = nb; k < na; k++) free(av[k]);
                na = nb;
            }
            if (end) break;
            continue;
        }
        if (tl < 1023) tok[tl++] = (char)c;
    }
    return rc;
}
