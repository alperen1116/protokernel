/* colors : show the 16 terminal colours */
#include <stdio.h>
int main(void) {
    for (int row = 0; row < 2; row++) {
        for (int i = 0; i < 8; i++) printf("\033[%d%dm  %2d  \033[0m", row ? 10 : 4, i, row * 8 + i);
        putchar('\n');
    }
    for (int i = 0; i < 8; i++) printf("\033[1;3%dm bold \033[0m", i);
    putchar('\n');
    return 0;
}
