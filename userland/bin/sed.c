/* sed [-n] 'COMMAND' [file...] : s\/old\/new\/[g] (literal text), \/text\/d, Nd, Np, \/text\/p, $d  -- no regular expressions */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    int i = 1, quiet = 0;
    if (i < argc && !strcmp(argv[i], "-n")) { quiet = 1; i++; }
    if (i >= argc) { fprintf(stderr, "usage: sed [-n] 'COMMAND' [file...]\n"); return 1; }
    char *cmd = strdup(argv[i++]), *addr = 0; long ln_addr = 0; int last_addr = 0;
    char *c = cmd;
    if (*c == '/') { addr = ++c; char *e = strchr(c, '/'); if (!e) { fprintf(stderr, "sed: bad address\n"); return 1; } *e = 0; c = e + 1; }
    else if (*c == '$') { last_addr = 1; c++; }
    else if (*c >= '0' && *c <= '9') { ln_addr = strtol(c, &c, 10); }
    char op = *c++, *from = 0, *to = 0; int global = 0;
    if (op == 's') {
        char d = *c++; from = c; char *e = strchr(c, d); if (!e) { fprintf(stderr, "sed: bad s command\n"); return 1; }
        *e = 0; to = e + 1; e = strchr(to, d); if (!e) { fprintf(stderr, "sed: bad s command\n"); return 1; }
        *e = 0; global = strchr(e + 1, 'g') != 0;
    } else if (op != 'd' && op != 'p') { fprintf(stderr, "sed: unsupported command '%c'\n", op); return 1; }
    int nf = argc - i;
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); i++; continue; }
        char *l = 0; size_t lc = 0; ssize_t n; long ln = 0;
        char *nextl = 0; size_t nc = 0; ssize_t nn = getline(&nextl, &nc, f);
        while (nn >= 0) {
            char *t = l; l = nextl; nextl = t; size_t t2 = lc; lc = nc; nc = t2; n = nn; nn = getline(&nextl, &nc, f);
            if (n && l[n - 1] == '\n') l[--n] = 0;
            ln++;
            int hit = (addr && strstr(l, addr)) || (ln_addr && ln == ln_addr) || (last_addr && nn < 0) || (!addr && !ln_addr && !last_addr);
            if (hit && op == 'd') continue;
            if (hit && op == 'p') { puts(l); if (!quiet) puts(l); continue; }
            if (hit && op == 's' && *from) {
                char out[8192]; size_t o = 0; char *s = l; int done = 0;
                for (;;) {
                    char *m = done && !global ? 0 : strstr(s, from);
                    if (!m) { strncpy(out + o, s, sizeof out - o - 1); out[sizeof out - 1] = 0; break; }
                    size_t pre = (size_t)(m - s); if (o + pre + strlen(to) + 2 >= sizeof out) break;
                    memcpy(out + o, s, pre); o += pre; memcpy(out + o, to, strlen(to)); o += strlen(to);
                    s = m + strlen(from); done = 1;
                }
                if (!quiet) puts(out);
                continue;
            }
            if (!quiet) puts(l);
        }
        free(l); free(nextl); if (nf) fclose(f); i++;
    } while (i < argc);
    return 0;
}
