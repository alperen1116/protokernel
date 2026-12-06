/* more [file...] : show text one screen at a time (space = page, Enter = line, q = quit) */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
static int tty = -1;
static int key(void) {
    char c;
    if (tty < 0 || read(tty, &c, 1) != 1) return 'q';
    return c;
}
int main(int argc, char **argv) {
    int i = 1, nf = argc - 1, rows = 24, quit = 0;
    tty = open("/dev/tty", O_RDONLY);
    struct termios old, raw; int have = tty >= 0 && tcgetattr(tty, &old) == 0;
    if (have) { raw = old; raw.c_lflag &= ~(unsigned)(ICANON | ECHO); tcsetattr(tty, 0, &raw); }
    do {
        FILE *f = nf ? fopen(argv[i], "r") : stdin;
        if (!f) { perror(argv[i]); i++; continue; }
        char l[4096]; int shown = 0;
        while (!quit && fgets(l, sizeof l, f)) {
            if (shown >= rows - 1) {
                fputs("\033[7m--More--\033[0m", stdout); fflush(stdout);
                int k = key();
                fputs("\r        \r", stdout);
                if (k == 'q' || k == 'Q' || k == 3) { quit = 1; break; }
                shown = k == '\n' || k == '\r' ? rows - 2 : 0;
            }
            fputs(l, stdout); shown++;
        }
        if (nf) fclose(f);
        i++;
    } while (i < argc && !quit);
    if (have) tcsetattr(tty, 0, &old);
    return 0;
}
