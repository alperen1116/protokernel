#ifndef _TERMIOS_H
#define _TERMIOS_H
typedef unsigned tcflag_t; typedef unsigned char cc_t;
struct termios { tcflag_t c_iflag, c_oflag, c_cflag, c_lflag; cc_t c_line; cc_t c_cc[19]; };
#define ISIG 1
#define ICANON 2
#define ECHO 8
#define ICRNL 0x100
#define VMIN 6
#define VTIME 5
#define TCSANOW 0
int tcgetattr(int, struct termios *); int tcsetattr(int, int, const struct termios *);
struct winsize { unsigned short ws_row, ws_col, ws_xpixel, ws_ypixel; };
#define TIOCGWINSZ 0x5413
int ioctl(int, unsigned long, ...);
#endif
