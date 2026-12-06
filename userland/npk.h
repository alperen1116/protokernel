/* npk.h - Neutron package (.npk) format, shared by npk(1) and the Software app in nwm.
 *
 *   NPK1\n
 *   name: foo\n version: 1.0\n desc: one line\n run: program-to-start (optional)\n
 *   \n                                     <- empty line ends the header
 *   entries:  u8 kind ('F' file | 'D' dir) | u16 mode | u16 pathlen | u32 datalen | path | data
 *
 * Packages are installed from local files only (no network). */
#ifndef NPK_H
#define NPK_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

#define NPK_DB "/var/lib/npk"
struct npkhdr { char name[48], version[24], desc[160], run[48]; long off, size; };

static int npk_valid_name(const char *s) {
    if (!*s || strlen(s) > 40) return 0;
    for (; *s; s++) if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-' || *s == '.' || *s == '_' || *s == '+')) return 0;
    return 1;
}
static int npk_header(const char *path, struct npkhdr *h) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    char buf[2048];
    long n = (long)read(fd, buf, sizeof buf - 1);
    h->size = (long)lseek(fd, 0, 2);
    close(fd);
    memset(h->name, 0, sizeof h->name); h->version[0] = h->desc[0] = h->run[0] = 0;
    if (n < 6) return -1;
    buf[n] = 0;
    if (strncmp(buf, "NPK1\n", 5)) return -1;
    long p = 5;
    for (;;) {
        char *e = memchr(buf + p, '\n', (size_t)(n - p));
        if (!e) return -1;                                  /* header must end with an empty line inside the first 2 KB */
        *e = 0;
        char *line = buf + p;
        p = (long)(e - buf) + 1;
        if (!*line) break;
        char *c = strchr(line, ':');
        if (!c) continue;
        *c++ = 0;
        while (*c == ' ') c++;
        if (!strcmp(line, "name")) snprintf(h->name, sizeof h->name, "%s", c);
        else if (!strcmp(line, "version")) snprintf(h->version, sizeof h->version, "%s", c);
        else if (!strcmp(line, "desc")) snprintf(h->desc, sizeof h->desc, "%s", c);
        else if (!strcmp(line, "run")) snprintf(h->run, sizeof h->run, "%s", c);
    }
    h->off = p;
    return npk_valid_name(h->name) ? 0 : -1;
}
static int npk_installed(const char *name) {
    char p[96];
    snprintf(p, sizeof p, NPK_DB "/%s.list", name);
    return access(p, F_OK) == 0;
}
#endif
