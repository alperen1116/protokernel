/* mktemp [-d] : create a unique file (or directory) in /tmp and print its name */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
int main(int argc, char **argv) {
    int dir = argc > 1 && !strcmp(argv[1], "-d");
    static const char cs[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    unsigned long seed = (unsigned long)time(0) * 2654435761UL + (unsigned long)getpid();
    for (int tries = 0; tries < 100; tries++) {
        char name[64] = "/tmp/tmp.";
        for (int k = 0; k < 6; k++) { seed = seed * 6364136223846793005UL + 1442695040888963407UL; name[9 + k] = cs[(seed >> 33) % 36]; }
        name[15] = 0;
        int ok = dir ? mkdir(name, 0700) == 0 : ({ int fd = open(name, O_CREAT | O_EXCL | O_WRONLY, 0600); if (fd >= 0) close(fd); fd >= 0; });
        if (ok) { puts(name); return 0; }
    }
    fprintf(stderr, "mktemp: cannot create\n");
    return 1;
}
