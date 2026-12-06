/* yes [STRING...] : repeat a line until killed */
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    char line[1024] = "y";
    if (argc > 1) { line[0] = 0; for (int i = 1; i < argc; i++) { if (i > 1) strcat(line, " "); strncat(line, argv[i], 900); } }
    for (;;) if (puts(line) < 0) return 0;
}
