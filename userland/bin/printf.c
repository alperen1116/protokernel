/* printf FORMAT [ARGUMENT...] : %s %d %i %u %x %X %o %c %% with escapes \n \t \\ \e */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int esc(const char *s, char *out) {
    int n = 0;
    for (; *s; s++) {
        if (*s != '\\' || !s[1]) { out[n++] = *s; continue; }
        s++;
        switch (*s) { case 'n': out[n++] = '\n'; break; case 't': out[n++] = '\t'; break; case 'r': out[n++] = '\r'; break;
                      case 'e': out[n++] = 27; break; case 'a': out[n++] = 7; break; case '0': out[n++] = 0; break;
                      default: out[n++] = *s; }
    }
    return n;
}
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: printf FORMAT [ARG...]\n"); return 1; }
    int ai = 2;
    do {
        int used = 0;
        for (const char *f = argv[1]; *f; f++) {
            if (*f == '\\' && f[1]) { char t[4]; char s2[3] = { f[0], f[1], 0 }; int n = esc(s2, t); fwrite(t, 1, (size_t)n, stdout); f++; continue; }
            if (*f != '%') { putchar(*f); continue; }
            char spec[32]; int k = 0; spec[k++] = *f++;
            while (*f && strchr("-+ #0123456789.", *f) && k < 20) spec[k++] = *f++;
            char c = *f; if (!c) break;
            const char *arg = ai < argc ? argv[ai] : "";
            if (c == '%') { putchar('%'); continue; }
            if (ai < argc) ai++;
            used = 1;
            char out[1024]; char buf[8];
            if (c == 's') { spec[k++] = 's'; spec[k] = 0; char tmp[1024]; esc(arg, tmp); tmp[strlen(arg) < 1000 ? strlen(arg) : 1000] = 0; esc(arg, tmp); snprintf(out, sizeof out, spec, tmp); }
            else if (c == 'c') { spec[k++] = 'c'; spec[k] = 0; snprintf(out, sizeof out, spec, arg[0]); }
            else if (strchr("diuxXo", c)) { spec[k++] = 'l'; spec[k++] = c == 'i' ? 'd' : c; spec[k] = 0; snprintf(out, sizeof out, spec, strtol(arg, 0, 0)); }
            else { buf[0] = '%'; buf[1] = c; buf[2] = 0; snprintf(out, sizeof out, "%s", buf); }
            fputs(out, stdout);
        }
        if (!used) break;
    } while (ai < argc);
    return 0;
}
