/* fortune - print a random line from /usr/share/fortune/fortunes.txt (Neutron package "fortune") */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
int main(void) {
    FILE *f = fopen("/usr/share/fortune/fortunes.txt", "r");
    if (!f) { fprintf(stderr, "fortune: no fortune file\n"); return 1; }
    static char l[128][200]; int n = 0;
    while (n < 128 && fgets(l[n], sizeof l[n], f)) if (l[n][0] > ' ') n++;
    if (!n) return 1;
    unsigned long seed = (unsigned long)time(0) * 6364136223846793005UL + (unsigned long)getpid();
    fputs(l[(seed >> 33) % (unsigned long)n], stdout);
    return 0;
}
