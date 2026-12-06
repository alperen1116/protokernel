/* which COMMAND... : find a program in PATH */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char **argv) {
    int rc = 0;
    const char *path = getenv("PATH"); if (!path) path = "/bin:/usr/bin";
    for (int i = 1; i < argc; i++) {
        char *d = strdup(path), full[512]; int found = 0;
        if (strchr(argv[i], '/')) { if (!access(argv[i], X_OK)) { puts(argv[i]); found = 1; } }
        else for (char *p = strtok(d, ":"); p && !found; p = strtok(NULL, ":")) {
            snprintf(full, sizeof full, "%s/%s", p, argv[i]);
            if (!access(full, X_OK)) { puts(full); found = 1; }
        }
        free(d);
        if (!found) rc = 1;
    }
    return rc;
}
