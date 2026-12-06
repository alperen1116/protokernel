/* neofetch : system information with the protokernel logo */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
struct pinfo { int pid, ppid, pgid, state; char name[24]; };
struct finfo { unsigned long nodes_used, nodes_max, bytes_used, mem_total, mem_free, ticks; };
struct fb_info { unsigned width, height, pitch, bpp; unsigned long size; };
static void cpuid(unsigned leaf, unsigned *a, unsigned *b, unsigned *c, unsigned *d) { __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(0)); }
static const char *logo[12] = {
    "     /protokernel/     ",
    "     | | | | | | |     ",
    "   .---------------.   ",
    "  =|  .---------.  |=  ",
    "  =|  | >_      |  |=  ",
    "  =|  |         |  |=  ",
    "  =|  '---------'  |=  ",
    "   '---------------'   ",
    "     | | | | | | |     ",
    "                       ",
    "                       ",
    "                       ",
};
int main(void) {
    char u[6][65]; memset(u, 0, sizeof u); syscall(63, (long)u, 0, 0, 0);
    long si[14] = {0}; syscall(99, (long)si, 0, 0, 0);
    struct finfo f = {0}; syscall(401, (long)&f, 0, 0, 0);
    char host[64] = "neutron"; gethostname(host, sizeof host - 1);
    const char *user = getenv("USER"); if (!user) user = "root";
    const char *sh = getenv("SHELL"); sh = sh ? (strrchr(sh, '/') ? strrchr(sh, '/') + 1 : sh) : "nsh";
    char brand[49] = "unknown"; unsigned a, b, c, d;
    cpuid(0x80000000u, &a, &b, &c, &d);
    if (a >= 0x80000004u) for (unsigned i = 0; i < 3; i++) { cpuid(0x80000002u + i, &a, &b, &c, &d); memcpy(brand + i * 16, &a, 4); memcpy(brand + i * 16 + 4, &b, 4); memcpy(brand + i * 16 + 8, &c, 4); memcpy(brand + i * 16 + 12, &d, 4); }
    brand[48] = 0; char *bp = brand; while (*bp == ' ') bp++;
    int de = 0; struct pinfo p;
    for (long i = 0; i < 64; i++) if (syscall(400, i, (long)&p, 0, 0) == 1 && !strcmp(p.name, "nwm")) de = 1;
    char res[32] = "console"; struct fb_info fi; int fd = open("/dev/fb0", O_RDWR);
    if (fd >= 0) { if (syscall(16, fd, 0x4600, (long)&fi, 0) >= 0) snprintf(res, sizeof res, "%ux%u", fi.width, fi.height); close(fd); }
    int cmds = 0; DIR *dir = opendir("/bin"); if (dir) { while (readdir(dir)) cmds++; closedir(dir); cmds -= 2; }
    char line[12][160]; int n = 0; long up = si[0];
    snprintf(line[n++], 160, "\033[1;32m%s\033[0m@\033[1;32m%s\033[0m", user, host);
    snprintf(line[n++], 160, "-----------------");
#define KV(k, ...) do { int o = snprintf(line[n], 160, "\033[1;32m%-8s\033[0m ", k); snprintf(line[n] + o, (size_t)(160 - o), __VA_ARGS__); n++; } while (0)
    KV("OS", "protokernel %s (%s)", u[2], u[4]);
    KV("Kernel", "%s %s", u[0], u[3]);
    KV("Uptime", "%ld min", up / 60);
    KV("Shell", "Neutron Shell (%s)", sh);
    KV("DE", "%s", de ? "Neutron (nwm)" : "none (text console)");
    KV("Screen", "%s", res);
    KV("CPU", "%s", bp);
    KV("Memory", "%lu MB / %lu MB", (f.mem_total - f.mem_free) >> 20, f.mem_total >> 20);
    KV("Commands", "%d in /bin", cmds);
    putchar('\n');
    for (int i = 0; i < 12; i++) {
        printf("  \033[%sm%s\033[0m  ", i == 0 ? "1;32;3" : (i == 4 ? "1;32" : "0;32"), logo[i]);
        if (i < n) fputs(line[i], stdout);
        else if (i == n + 1) { for (int k = 0; k < 8; k++) printf("\033[4%dm  ", k); fputs("\033[0m", stdout); }
        else if (i == n + 2) { for (int k = 0; k < 8; k++) printf("\033[10%dm  ", k); fputs("\033[0m", stdout); }
        putchar('\n');
    }
    putchar('\n');
    return 0;
}
