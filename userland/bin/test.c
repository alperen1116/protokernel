/* test EXPR : -e -f -d -r -w -x -s -z -n, = != -eq -ne -lt -le -gt -ge, ! */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
int main(int argc, char **argv) {
    int neg = 0, a = 1;
    if (argc > 1 && !strcmp(argv[1], "!")) { neg = 1; a = 2; }
    int n = argc - a, r = 0; char **v = argv + a;
    struct stat st;
    if (n == 1) r = v[0][0] != 0;
    else if (n == 2 && v[0][0] == '-') {
        char o = v[0][1];
        if (o == 'z') r = !v[1][0]; else if (o == 'n') r = v[1][0] != 0;
        else if (o == 'r') r = !access(v[1], R_OK); else if (o == 'w') r = !access(v[1], W_OK); else if (o == 'x') r = !access(v[1], X_OK);
        else if (stat(v[1], &st) < 0) r = 0;
        else if (o == 'e') r = 1; else if (o == 'f') r = S_ISREG(st.st_mode); else if (o == 'd') r = S_ISDIR(st.st_mode); else if (o == 's') r = st.st_size > 0;
    } else if (n == 3) {
        long x = atol(v[0]), y = atol(v[2]); const char *o = v[1];
        if (!strcmp(o, "=") || !strcmp(o, "==")) r = !strcmp(v[0], v[2]); else if (!strcmp(o, "!=")) r = strcmp(v[0], v[2]) != 0;
        else if (!strcmp(o, "-eq")) r = x == y; else if (!strcmp(o, "-ne")) r = x != y; else if (!strcmp(o, "-lt")) r = x < y;
        else if (!strcmp(o, "-le")) r = x <= y; else if (!strcmp(o, "-gt")) r = x > y; else if (!strcmp(o, "-ge")) r = x >= y;
    }
    return neg ? r : !r;
}
