/* matrix - falling green characters; any key press is not needed, runs about 12 seconds or until Ctrl+C */
#include <stdio.h>
#include <unistd.h>
#include <time.h>
#define W 78
#define H 22
int main(void) {
    unsigned long s = (unsigned long)time(0) ^ ((unsigned long)getpid() << 16);
    int head[W], len[W], delay[W];
#define RND() (s = s * 6364136223846793005UL + 1442695040888963407UL, (int)(s >> 40))
    for (int i = 0; i < W; i++) { head[i] = -(RND() % H); len[i] = 4 + RND() % 12; delay[i] = RND() % 3; }
    fputs("\033[2J\033[?25l", stdout);
    for (int frame = 0; frame < 200; frame++) {
        for (int x = 0; x < W; x++) {
            if (frame % 3 < delay[x]) continue;
            int y = head[x]++;
            if (y >= 0 && y < H) printf("\033[%d;%dH\033[1;37m%c", y + 1, x + 1, 33 + RND() % 90);
            int t = y - 1;
            if (t >= 0 && t < H) printf("\033[%d;%dH\033[0;32m%c", t + 1, x + 1, 33 + RND() % 90);
            int e = y - len[x];
            if (e >= 0 && e < H) printf("\033[%d;%dH ", e + 1, x + 1);
            if (head[x] - len[x] > H) { head[x] = -(RND() % 8); len[x] = 4 + RND() % 12; }
        }
        fflush(stdout);
        usleep(60000);
    }
    fputs("\033[0m\033[?25h\033[2J\033[H", stdout);
    return 0;
}
