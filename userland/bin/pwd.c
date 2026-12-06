#include <stdio.h>
#include <unistd.h>
#include <limits.h>
int main(void) { char b[PATH_MAX]; if (!getcwd(b, sizeof b)) { perror("pwd"); return 1; } puts(b); return 0; }
