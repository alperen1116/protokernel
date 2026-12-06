/* du [-s] [-h] [PATH...] : disk usage in KB */
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
static int summary, human;
static void show(long kb, const char *p) {
    if (human) { if (kb >= 1024) printf("%ld.%ldM\t%s\n", kb / 1024, kb * 10 / 1024 % 10, p); else printf("%ldK\t%s\n", kb, p); }
    else printf("%ld\t%s\n", kb, p);
}
static long walk(const char *path, int top) {
    struct stat st;
    if (stat(path, &st) < 0) { perror(path); return 0; }
    long total = (st.st_size + 1023) / 1024;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d))) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                char sub[1024];
                snprintf(sub, sizeof sub, "%s%s%s", path, strcmp(path, "/") ? "/" : "", e->d_name);
                total += walk(sub, 0);
            }
            closedir(d);
        }
        if (!summary || top) show(total, path);
    } else if (top || !summary) { if (top) show(total, path); }
    return total;
}
int main(int argc, char **argv) {
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
        for (char *p = argv[i] + 1; *p; p++) { if (*p == 's') summary = 1; else if (*p == 'h') human = 1; }
    if (i >= argc) walk(".", 1);
    for (; i < argc; i++) walk(argv[i], 1);
    return 0;
}
