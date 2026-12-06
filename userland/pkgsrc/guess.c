/* guess - number guessing game (Neutron package "guess") */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
int main(void) {
    unsigned long seed = (unsigned long)time(0) * 2654435761UL + (unsigned long)getpid() * 40503UL;
    int secret = (int)((seed >> 7) % 100) + 1, tries = 0;
    char l[64];
    puts("\033[1;36mGuess the number\033[0m - I am thinking of a number from 1 to 100.");
    for (;;) {
        fputs("> ", stdout); fflush(stdout);
        if (!fgets(l, sizeof l, stdin)) return 0;
        int g = atoi(l);
        if (g < 1 || g > 100) { puts("Enter a number from 1 to 100."); continue; }
        tries++;
        if (g < secret) puts("higher"); else if (g > secret) puts("lower");
        else { printf("\033[1;32mCorrect!\033[0m You needed %d %s.\n", tries, tries == 1 ? "try" : "tries"); return 0; }
    }
}
