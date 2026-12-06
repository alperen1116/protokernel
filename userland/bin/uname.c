/* uname [-a] [-s] [-n] [-r] [-v] [-m] */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char **argv) {
    char u[6][65];
    if (syscall(63, (long)u, 0, 0, 0) < 0) { perror("uname"); return 1; }
    int mask = 0;
    for (int i = 1; i < argc; i++)
        for (char *p = argv[i] + 1; *p; p++)
            switch (*p) { case 'a': mask |= 0x1F; break; case 's': mask |= 1; break; case 'n': mask |= 2; break;
                          case 'r': mask |= 4; break; case 'v': mask |= 8; break; case 'm': mask |= 16; break; }
    if (!mask) mask = 1;
    int first = 1;
    for (int k = 0; k < 5; k++) {
        if (!(mask & (1 << k))) continue;
        int idx = k == 4 ? 4 : k;
        printf("%s%s", first ? "" : " ", u[idx]);
        first = 0;
    }
    putchar('\n');
    return 0;
}
