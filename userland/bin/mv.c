/* mv src... dest */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: mv src... dest\n"); return 1; }
    const char *dest = argv[argc - 1];
    struct stat st;
    int dest_dir = stat(dest, &st) == 0 && S_ISDIR(st.st_mode), rc = 0;
    if (argc > 3 && !dest_dir) { fprintf(stderr, "mv: target '%s' is not a directory\n", dest); return 1; }
    for (int i = 1; i < argc - 1; i++) {
        char t[256];
        if (dest_dir) { const char *b = strrchr(argv[i], '/'); snprintf(t, sizeof t, "%s/%s", dest, b ? b + 1 : argv[i]); }
        else snprintf(t, sizeof t, "%s", dest);
        if (rename(argv[i], t) < 0) { fprintf(stderr, "mv: %s: %s\n", argv[i], strerror(errno)); rc = 1; }
    }
    return rc;
}
