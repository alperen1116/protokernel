/* expr A OP B   (+ - * / % = != < <= > >=)  or  expr STRING : length */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    if (argc == 2) { puts(argv[1]); return !argv[1][0] || !strcmp(argv[1], "0"); }
    if (argc == 3 && !strcmp(argv[1], "length")) { printf("%zu\n", strlen(argv[2])); return 0; }
    if (argc != 4) { fprintf(stderr, "usage: expr A OP B\n"); return 2; }
    long a = atol(argv[1]), b = atol(argv[3]), r; const char *o = argv[2];
    if (!strcmp(o, "+")) r = a + b; else if (!strcmp(o, "-")) r = a - b; else if (!strcmp(o, "*")) r = a * b;
    else if (!strcmp(o, "/")) { if (!b) { fprintf(stderr, "expr: division by zero\n"); return 2; } r = a / b; }
    else if (!strcmp(o, "%")) { if (!b) { fprintf(stderr, "expr: division by zero\n"); return 2; } r = a % b; }
    else if (!strcmp(o, "=")) r = !strcmp(argv[1], argv[3]); else if (!strcmp(o, "!=")) r = strcmp(argv[1], argv[3]) != 0;
    else if (!strcmp(o, "<")) r = a < b; else if (!strcmp(o, "<=")) r = a <= b; else if (!strcmp(o, ">")) r = a > b; else if (!strcmp(o, ">=")) r = a >= b;
    else { fprintf(stderr, "expr: unknown operator %s\n", o); return 2; }
    printf("%ld\n", r);
    return r == 0;
}
