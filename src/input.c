/* input.c - PS/2 mouse, the /dev/input event stream and the /dev/fb0 framebuffer device.
 *
 * A graphical program (the Neutron Window Manager) takes over the screen like this:
 *   ioctl(fb,    FB_GETINFO, &info)  size and format of the framebuffer
 *   ioctl(fb,    FB_MAP, 0)          maps the framebuffer into the process; the text console stops drawing
 *   ioctl(input, INPUT_GRAB, 0)      keyboard + mouse events now go to /dev/input instead of the tty
 *   read(input, events, n)           8-byte struct input_event records (blocking)
 * When the process exits the console and the tty keyboard come back automatically. */
#include "kernel.h"

#define QSIZE 256
static struct input_event q[QSIZE];
static u32 q_r, q_w;
static int grab_pid;                         /* process that owns keyboard + mouse, 0 = nobody */
static int fb_pid;                           /* process that has the framebuffer mapped */
static int q_chan;                           /* sleep channel */

/* ---------- PS/2 controller ---------- */
static void kbc_wait_w(void) { for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) ; }
static int  kbc_wait_r(void) { for (int i = 0; i < 100000; i++) if (inb(0x64) & 1) return 1; return 0; }

static void mouse_cmd(u8 c) {
    kbc_wait_w(); outb(0x64, 0xD4);
    kbc_wait_w(); outb(0x60, c);
    if (kbc_wait_r()) inb(0x60);             /* ACK (0xFA) */
}

void input_init(void) {
    for (int i = 0; i < 16 && (inb(0x64) & 1); i++) inb(0x60);   /* flush */
    kbc_wait_w(); outb(0x64, 0xA8);                              /* enable the auxiliary (mouse) port */
    kbc_wait_w(); outb(0x64, 0x20);                              /* read the controller configuration */
    u8 cfg = kbc_wait_r() ? inb(0x60) : 0;
    cfg |= 2; cfg &= (u8)~0x20;                                  /* enable IRQ12, enable mouse clock */
    kbc_wait_w(); outb(0x64, 0x60);
    kbc_wait_w(); outb(0x60, cfg);
    mouse_cmd(0xF6);                                             /* defaults */
    mouse_cmd(0xF4);                                             /* start streaming */
}

static void push(struct input_event *e) {
    if (q_w - q_r >= QSIZE) q_r++;                               /* queue full: drop the oldest */
    q[q_w++ % QSIZE] = *e;
    wakeup(&q_chan);
}

int input_grabbed(void) { return grab_pid != 0; }

void input_push_key(u8 code, u8 flags) {
    struct input_event e = { 1, flags, code, 0, 0, 0 };
    push(&e);
}

void input_push_mouse(int buttons, int dx, int dy) {
    if (!grab_pid) return;
    struct input_event e = { 2, (u8)(buttons & 7), 0, 0, (s16)dx, (s16)dy };
    push(&e);
}

void mouse_irq(void) {
    static u8 pkt[3];
    static int n;
    for (;;) {
        u8 st = inb(0x64);
        if (!(st & 1) || !(st & 0x20)) break;
        u8 b = inb(0x60);
        if (n == 0 && !(b & 8)) continue;                        /* out of sync: wait for a first byte */
        pkt[n++] = b;
        if (n < 3) continue;
        n = 0;
        if (!grab_pid) continue;
        int dx = pkt[1] - ((pkt[0] << 4) & 0x100);
        int dy = pkt[2] - ((pkt[0] << 3) & 0x100);
        struct input_event e = { 2, (u8)(pkt[0] & 7), 0, 0, (s16)dx, (s16)-dy };
        push(&e);
    }
}

s64 input_read(void *buf, u64 n, int nonblock) {
    u64 max = n / sizeof(struct input_event);
    if (!max) return -EINVAL;
    for (;;) {
        if (q_w != q_r) break;
        if (nonblock) return -EAGAIN;
        if (sig_interrupted()) return -EINTR;
        sleep_on(&q_chan);
    }
    struct input_event *out = buf;
    u64 got = 0;
    while (got < max && q_w != q_r) out[got++] = q[q_r++ % QSIZE];
    return (s64)(got * sizeof(struct input_event));
}

/* ---------- framebuffer and grab control (called from ioctl) ---------- */
s64 gfx_ioctl(int dev, u64 req, u64 arg) {
    if (dev == DEV_FB) {
        struct fb_info info;
        u64 phys;
        console_fbinfo(&phys, &info.width, &info.height, &info.pitch, &info.bpp);
        info.size = (u64)info.pitch * info.height;
        if (!phys) return -ENODEV;
        if (req == FB_GETINFO) {
            if (!uptr_ok(arg, sizeof info)) return -EFAULT;
            *(struct fb_info *)arg = info;
            return 0;
        }
        if (req == FB_MAP) {
            if (fb_pid && fb_pid != cur->pid) return -EBUSY;
            u64 r = proc_map_phys(USER_FB, phys, info.size);
            if (r) return -ENOMEM;
            fb_pid = cur->pid;
            console_set_enabled(0);
            return (s64)USER_FB;
        }
        return -EINVAL;
    }
    if (dev == DEV_INPUT) {
        if (req == INPUT_GRAB) {
            if (grab_pid && grab_pid != cur->pid) return -EBUSY;
            grab_pid = cur->pid;
            q_r = q_w = 0;
            return 0;
        }
        if (req == INPUT_RELEASE) { if (grab_pid == cur->pid) grab_pid = 0; return 0; }
        return -EINVAL;
    }
    return -ENOTTY;
}

/* a process is going away: give the screen and the keyboard back to the text console */
void gfx_release(int pid) {
    if (grab_pid == pid) grab_pid = 0;
    if (fb_pid == pid) { fb_pid = 0; console_set_enabled(1); }
}
