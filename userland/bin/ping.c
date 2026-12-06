/* ping : send ICMP echo requests (ping [-c COUNT] ADDRESS); needs a configured interface, see ifconfig */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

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

int main(int argc, char **argv) {
    int count = 4, ai = 1;
    if (argc >= 3 && !strcmp(argv[1], "-c")) { count = atoi(argv[2]); ai = 3; }
    unsigned ip;
    if (ai >= argc || parse_ip(argv[ai], &ip) < 0) { printf("usage: ping [-c COUNT] A.B.C.D\n"); return 1; }
    int ok = 0;
    for (int i = 0; i < count; i++) {
        long r = syscall(405, (long)ip, 1000, 0, 0);
        if (r >= 0) {
            ok++;
            if (r < 10) printf("reply from %s: seq=%d time<10 ms\n", argv[ai], i + 1);
            else printf("reply from %s: seq=%d time=%ld ms\n", argv[ai], i + 1, r);
        } else if (r == -101) { printf("ping: network not configured (ifconfig eth0 IP ...)\n"); return 1; }
        else if (r == -19) { printf("ping: no network interface\n"); return 1; }
        else printf("request timeout: seq=%d\n", i + 1);
        if (i + 1 < count) usleep(500000);
    }
    printf("%d sent, %d received\n", count, ok);
    return ok ? 0 : 1;
}
