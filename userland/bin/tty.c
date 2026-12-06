#include <stdio.h>
#include <unistd.h>
int main(void) { if (isatty(0)) { puts("/dev/tty"); return 0; } puts("not a tty"); return 1; }
