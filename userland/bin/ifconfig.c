/* ifconfig : show the network interface, or set a static address:  ifconfig eth0 IP [NETMASK [GATEWAY]] */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

struct netinfo { unsigned char present, link, mac[6]; unsigned ip, mask, gw, rx, tx; unsigned short vid, pid; char name[16]; };

static int parse_ip(const char *s, unsigned *out) {
    unsigned v = 0; int n = 0;
    while (*s) {
        if (*s < '0' || *s > '9') return -1;
        unsigned b = 0;
        while (*s >= '0' && *s <= '9') { b = b * 10 + (unsigned)(*s++ - '0'); if (b > 255) return -1; }
        v = (v << 8) | b; n++;
        if (*s == '.') s++; else if (*s) return -1;
    }
    if (n != 4) return -1;
    *out = v;
    return 0;
}
static void pip(unsigned v) { printf("%u.%u.%u.%u", v >> 24, (v >> 16) & 255, (v >> 8) & 255, v & 255); }

int main(int argc, char **argv) {
    struct netinfo i;
    if (syscall(403, (long)&i, 0, 0, 0) < 0 || !i.present) {
        printf("ifconfig: no supported network interface (see `dmesg | grep net`)\n");
        return 1;
    }
    if (argc >= 3) {
        unsigned ip, mask = 0xFFFFFF00u, gw = 0;
        if (parse_ip(argv[2], &ip) < 0) { printf("ifconfig: bad address '%s'\n", argv[2]); return 1; }
        if (argc >= 4 && parse_ip(argv[3], &mask) < 0) { printf("ifconfig: bad netmask '%s'\n", argv[3]); return 1; }
        if (argc >= 5 && parse_ip(argv[4], &gw) < 0) { printf("ifconfig: bad gateway '%s'\n", argv[4]); return 1; }
        if (syscall(404, (long)ip, (long)mask, (long)gw, 0) < 0) { printf("ifconfig: cannot configure\n"); return 1; }
        syscall(403, (long)&i, 0, 0, 0);
    } else if (argc == 2 && strcmp(argv[1], "eth0") != 0) {
        printf("usage: ifconfig [eth0 IP [NETMASK [GATEWAY]]]\n");
        return 1;
    }
    printf("eth0  %s  (%04x:%04x)  link %s\n", i.name, i.vid, i.pid, i.link ? "up" : "down");
    printf("      HWaddr %02x:%02x:%02x:%02x:%02x:%02x\n", i.mac[0], i.mac[1], i.mac[2], i.mac[3], i.mac[4], i.mac[5]);
    if (i.ip) { printf("      inet "); pip(i.ip); printf("  mask "); pip(i.mask); printf("  gateway "); pip(i.gw); printf("\n"); }
    else printf("      not configured (ifconfig eth0 IP [NETMASK [GATEWAY]])\n");
    printf("      RX frames %u  TX frames %u\n", i.rx, i.tx);
    return 0;
}
