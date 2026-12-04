#include <stdio.h>
#include <unistd.h>
int main(void) { char b[65]; if (gethostname(b, sizeof b) < 0) return 1; puts(b); return 0; }
