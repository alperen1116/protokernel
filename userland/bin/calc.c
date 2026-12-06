/* calc [EXPRESSION] : integer calculator, + - * / % ** ( ) and 0x hex; without arguments reads lines from stdin */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
static const char *p; static int bad;
static long expr(void);
static void ws(void) { while (isspace((unsigned char)*p)) p++; }
static long prim(void) {
    ws();
    if (*p == '(') { p++; long v = expr(); ws(); if (*p == ')') p++; else bad = 1; return v; }
    if (*p == '-') { p++; return -prim(); }
    if (*p == '+') { p++; return prim(); }
    if (isdigit((unsigned char)*p)) { char *e; long v = strtol(p, &e, 0); p = e; return v; }
    bad = 1; return 0;
}
static long pw(void) { long b = prim(); ws(); if (p[0] == '*' && p[1] == '*') { p += 2; long e = pw(), r = 1; if (e < 0) { bad = 1; return 0; } while (e-- > 0) r *= b; return r; } return b; }
static long term(void) {
    long v = pw();
    for (;;) {
        ws();
        if (*p == '*' && p[1] != '*') { p++; v *= pw(); }
        else if (*p == '/' || *p == '%') { char o = *p++; long r = pw(); if (!r) { bad = 2; return 0; } v = o == '/' ? v / r : v % r; }
        else return v;
    }
}
static long expr(void) {
    long v = term();
    for (;;) { ws(); if (*p == '+') { p++; v += term(); } else if (*p == '-') { p++; v -= term(); } else return v; }
}
static void eval(const char *s) {
    p = s; bad = 0; long v = expr(); ws();
    if (bad == 2) puts("calc: division by zero");
    else if (bad || *p) puts("calc: syntax error");
    else printf("%ld  (0x%lx)\n", v, v);
}
int main(int argc, char **argv) {
    if (argc > 1) { char b[512] = ""; for (int i = 1; i < argc; i++) { strncat(b, argv[i], 200); strcat(b, " "); } eval(b); return 0; }
    char l[512];
    if (isatty(0)) fputs("calc> ", stdout);
    while (fgets(l, sizeof l, stdin)) { if (l[0] != '\n') eval(l); if (isatty(0)) fputs("calc> ", stdout); }
    return 0;
}
