/* lsusb : list the USB devices the kernel found at boot */
#include <stdio.h>
#include <unistd.h>
int main(void) {
    struct { unsigned short vid, pid; unsigned char cls, speed, port, kind; } d;
    static const char *spd[] = { "?", "full-speed (12M)", "low-speed (1.5M)", "high-speed (480M)", "super-speed (5G)" };
    static const char *drv[] = { "no driver", "HID mouse", "HID keyboard", "hub (not supported)", "HID keyboard + mouse" };
    int n = 0;
    for (long i = 0; syscall(402, i, (long)&d, 0, 0) == 1; i++, n++)
        printf("Port %2d  ID %04x:%04x  class %02x  %-18s %s\n", d.port, d.vid, d.pid, d.cls,
               d.speed < 5 ? spd[d.speed] : "?", d.kind < 5 ? drv[d.kind] : "?");
    if (!n) printf("No USB devices found. See `dmesg | grep usb` for details.\n");
    return 0;
}
