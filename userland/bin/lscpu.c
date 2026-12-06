/* lscpu : CPU information read with the CPUID instruction */
#include <stdio.h>
#include <string.h>
static void cpuid(unsigned leaf, unsigned sub, unsigned *a, unsigned *b, unsigned *c, unsigned *d) {
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(sub));
}
int main(void) {
    unsigned a, b, c, d, maxl; char vendor[13], brand[49];
    cpuid(0, 0, &maxl, &b, &c, &d);
    memcpy(vendor, &b, 4); memcpy(vendor + 4, &d, 4); memcpy(vendor + 8, &c, 4); vendor[12] = 0;
    cpuid(0x80000000u, 0, &a, &b, &c, &d);
    if (a >= 0x80000004u) for (unsigned i = 0; i < 3; i++) { cpuid(0x80000002u + i, 0, &a, &b, &c, &d); memcpy(brand + i * 16, &a, 4); memcpy(brand + i * 16 + 4, &b, 4); memcpy(brand + i * 16 + 8, &c, 4); memcpy(brand + i * 16 + 12, &d, 4); }
    else strcpy(brand, "unknown");
    brand[48] = 0;
    char *bp = brand; while (*bp == ' ') bp++;
    unsigned ea, eb, ec, ed; cpuid(1, 0, &ea, &eb, &ec, &ed);
    unsigned fam = ea >> 8 & 15, mod = ea >> 4 & 15, step = ea & 15;
    if (fam == 15) fam += ea >> 20 & 255;
    if (fam == 6 || fam == 15) mod += (ea >> 12 & 0xF0);
    printf("Architecture:   x86_64\nVendor:         %s\nModel name:     %s\nFamily:         %u\nModel:          %u\nStepping:       %u\nLogical CPUs:   %u (this kernel uses 1)\nCPUID leaves:   %u\n", vendor, bp, fam, mod, step, eb >> 16 & 255, maxl);
    static const struct { int reg, bit; const char *n; } f[] = {
        {0,0,"fpu"},{0,4,"tsc"},{0,5,"msr"},{0,6,"pae"},{0,9,"apic"},{0,11,"sep"},{0,15,"cmov"},{0,16,"pat"},{0,23,"mmx"},{0,25,"sse"},{0,26,"sse2"},{0,28,"ht"},
        {1,0,"sse3"},{1,1,"pclmulqdq"},{1,9,"ssse3"},{1,12,"fma"},{1,19,"sse4_1"},{1,20,"sse4_2"},{1,22,"movbe"},{1,23,"popcnt"},{1,25,"aes"},{1,28,"avx"},{1,29,"f16c"},{1,30,"rdrand"},{1,5,"vmx"},{1,31,"hypervisor"} };
    unsigned rg[2] = { ed, ec };
    fputs("Flags:         ", stdout);
    for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++) if (rg[f[i].reg] >> f[i].bit & 1) printf(" %s", f[i].n);
    if (maxl >= 7) { cpuid(7, 0, &a, &b, &c, &d); if (b & 32) fputs(" avx2", stdout); if (b & 8) fputs(" bmi1", stdout); if (b & 256) fputs(" bmi2", stdout); }
    cpuid(0x80000001u, 0, &a, &b, &c, &d);
    if (d >> 29 & 1) fputs(" lm", stdout);
    if (d >> 20 & 1) fputs(" nx", stdout);
    putchar('\n');
    return 0;
}
