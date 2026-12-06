/* usb.c - xHCI host controller driver (USB 1.1 / 2.0 / 3.x root ports) with HID boot-protocol
 * keyboard and mouse.  Polled: usb_poll() runs from the timer interrupt (100 Hz).
 * Not supported yet: USB hubs, hot-plug (devices are found at boot), other HID devices.
 * Everything that happens is logged with klog(), so `dmesg | grep usb` shows what was found. */
#include "kernel.h"

/* ---------------- tiny logger ---------------- */
static char lb[220]; static int ll;
static void lc(char c) { if (ll < (int)sizeof lb - 2) lb[ll++] = c; }
static void ls(const char *s) { while (*s) lc(*s++); }
static void lx(u32 v, int d) { for (int i = d - 1; i >= 0; i--) lc("0123456789abcdef"[(v >> (i * 4)) & 15]); }
static void ld(u32 v) { char t[12]; int n = 0; if (!v) t[n++] = '0'; while (v) { t[n++] = (char)('0' + v % 10); v /= 10; } while (n) lc(t[--n]); }
static void lend(void) { lc('\n'); lb[ll] = 0; klog(lb); ll = 0; }

static void udelay(u32 us) { for (u32 i = 0; i < us; i++) outb(0x80, 0); }
#define WAIT(cond, ms) ({ int _ok = 0; for (int _i = 0; _i < (ms) * 10; _i++) { if (cond) { _ok = 1; break; } udelay(100); } _ok; })
static inline void mb(void) { __asm__ volatile("mfence" ::: "memory"); }

/* ---------------- PCI ---------------- */
static u32 pci_rd(int b, int d, int f, int off) {
    outl(0xCF8, 0x80000000u | (u32)(b << 16) | (u32)(d << 11) | (u32)(f << 8) | (u32)(off & 0xFC));
    return inl(0xCFC);
}
static void pci_wr(int b, int d, int f, int off, u32 v) {
    outl(0xCF8, 0x80000000u | (u32)(b << 16) | (u32)(d << 11) | (u32)(f << 8) | (u32)(off & 0xFC));
    outl(0xCFC, v);
}

/* Map an MMIO range (uncached) at a fresh kernel virtual address. Physical registers can be anywhere
 * (UEFI puts 64-bit BARs above 512 GB), so they get an alias in the 4 GB..8 GB window of the kernel's
 * shared page tables, which every process sees. */
static u64 alias_next = 0x100000000UL;
static void *map_mmio(u64 phys) {
    if (phys < 0x100000000UL) {                             /* inside the identity map: just make that 2 MB page uncached */
        u64 *pml4 = (u64 *)(read_cr3() & ~0xFFFUL);
        u64 *pdpt = (u64 *)(pml4[0] & ~0xFFFUL);
        u64 e = pdpt[(phys >> 30) & 511];
        if (!(e & 1) || (e & 0x80)) return 0;
        u64 *pde = &((u64 *)(e & ~0xFFFUL))[(phys >> 21) & 511];
        if (!(*pde & 1) || !(*pde & 0x80)) return 0;
        *pde |= 0x18;
        write_cr3(read_cr3());
        return (void *)phys;
    }
    u64 va = alias_next;
    if (va >= 0x200000000UL) return 0;
    alias_next += 0x200000;
    u64 *pml4 = (u64 *)(read_cr3() & ~0xFFFUL);
    if (!(pml4[0] & 1)) return 0;
    u64 *pdpt = (u64 *)(pml4[0] & ~0xFFFUL);
    u64 *pe = &pdpt[(va >> 30) & 511];
    if (!(*pe & 1)) {
        u64 pd = pmm_alloc();
        if (!pd) return 0;
        *pe = pd | 3;
    }
    u64 *pd = (u64 *)(*pe & ~0xFFFUL);
    pd[(va >> 21) & 511] = (phys & ~0x1FFFFFUL) | 0x83 | 0x18;      /* 2 MB, present, writable, PCD | PWT */
    write_cr3(read_cr3());
    return (void *)(va + (phys & 0x1FFFFF));
}

/* ---------------- xHCI structures ---------------- */
struct trb { u32 d0, d1, d2, d3; };
struct ring { struct trb *t; int enq, cyc; };
#define RING_N 256

struct hid {                                                /* one HID boot interface (keyboard or mouse) */
    int kind;                                               /* 1 mouse, 2 keyboard */
    u8  iface, dci, mps;
    int epmps, epint;
    struct ring ring;
    u64 rbuf;                                               /* report buffer (physical = virtual) */
    u8  prev[8];
    u16 dlen;                                               /* length of the HID report descriptor */
    int lay_ok, rid;                                        /* parsed mouse layout (report protocol) */
    int bt_off, x_off, x_sz, y_off, y_sz, x_sg, y_sg;       /* bit offsets (after the report ID byte) */
};
struct usbdev {
    int slot, port, speed, kind;                            /* kind: 0 other, 1 mouse, 2 keyboard, 3 hub, 4 mouse+keyboard */
    u16 vid, pid;
    u8  cls, sub, proto;
    struct ring ep0;
    u64 in_ctx, out_ctx, buf;                               /* buf: +0 control data (1 KB), +2048 reports */
    struct hid h[2];
    int nh;
};
#define MAXDEV 8
static struct usbdev devs[MAXDEV];
static int ndev;

static volatile u8  *capb;
static volatile u32 *op, *rt, *dbell;
static int ctxsz, maxports, maxslots;
static u64 *dcbaa;
static struct ring cmdr;
static struct trb *evr;
static int ev_deq, ev_cyc;
static u64 evr_phys;
static int usb_live;

static volatile int cmd_done, cmd_code, cmd_slot;
static volatile int ctl_done, ctl_code;
static volatile u64 ctl_wait;

static u32 rd32(volatile u32 *p) { return *p; }
static void wr64(volatile u32 *lo, u64 v) { lo[0] = (u32)v; lo[1] = (u32)(v >> 32); }

static u64 ring_push(struct ring *r, u32 d0, u32 d1, u32 d2, u32 d3) {
    struct trb *x = &r->t[r->enq];
    x->d0 = d0; x->d1 = d1; x->d2 = d2;
    mb();
    x->d3 = (d3 & ~1u) | (u32)r->cyc;
    u64 addr = (u64)x;
    if (++r->enq == RING_N - 1) {                           /* last slot is a link back to the start */
        struct trb *l = &r->t[RING_N - 1];
        l->d0 = (u32)(u64)r->t; l->d1 = (u32)((u64)r->t >> 32); l->d2 = 0;
        mb();
        l->d3 = (6u << 10) | 2u | (u32)r->cyc;              /* LINK, toggle cycle */
        r->enq = 0; r->cyc ^= 1;
    }
    return addr;
}
static void ring_init(struct ring *r, u64 page) { r->t = (struct trb *)page; r->enq = 0; r->cyc = 1; }

/* ---------------- events ---------------- */
static void report(struct usbdev *d, struct hid *h);

static void handle_event(struct trb *e) {
    u32 type = (e->d3 >> 10) & 63;
    if (type == 33) {                                       /* command completion */
        cmd_code = (int)(e->d2 >> 24); cmd_slot = (int)(e->d3 >> 24); cmd_done = 1;
    } else if (type == 32) {                                /* transfer event */
        int slot = (int)(e->d3 >> 24), ep = (int)((e->d3 >> 16) & 31), code = (int)(e->d2 >> 24);
        u64 ptr = ((u64)e->d1 << 32) | e->d0;
        if (ep == 1 && ptr == ctl_wait) { ctl_code = code; ctl_done = 1; return; }
        for (int i = 0; i < ndev; i++) {
            struct usbdev *d = &devs[i];
            if (d->slot != slot) continue;
            for (int k = 0; k < d->nh; k++)
                if (d->h[k].dci == ep) { if (code == 1 || code == 13) report(d, &d->h[k]); return; }
        }
    }
}

static void process_events(void) {
    int any = 0;
    for (;;) {
        struct trb *e = &evr[ev_deq];
        if ((e->d3 & 1) != (u32)ev_cyc) break;
        struct trb copy = *e;
        if (++ev_deq == RING_N) { ev_deq = 0; ev_cyc ^= 1; }
        handle_event(&copy);
        any = 1;
    }
    if (any) {
        wr64(&rt[14], (evr_phys + (u64)ev_deq * 16) | 8);   /* ERDP, clear Event Handler Busy */
    }
}

void usb_poll(void) { if (usb_live) process_events(); }

static int command(u32 d0, u32 d1, u32 d3) {
    cmd_done = 0;
    ring_push(&cmdr, d0, d1, 0, d3);
    mb();
    dbell[0] = 0;
    if (!WAIT((process_events(), cmd_done), 1000)) return -1;
    return cmd_code;
}

/* ---------------- control transfers on endpoint 0 ---------------- */
static int control(struct usbdev *d, u8 reqtype, u8 req, u16 val, u16 idx, u16 len, int in) {
    u32 trt = len ? (in ? 3u : 2u) : 0u;
    u64 buf = d->buf;
    ring_push(&d->ep0, (u32)reqtype | ((u32)req << 8) | ((u32)val << 16), (u32)idx | ((u32)len << 16), 8,
              (2u << 10) | (1u << 6) | (trt << 16));
    if (len) ring_push(&d->ep0, (u32)buf, (u32)(buf >> 32), len, (3u << 10) | (in ? (1u << 16) : 0u) | (1u << 2));
    ctl_done = 0;
    ctl_wait = ring_push(&d->ep0, 0, 0, 0, (4u << 10) | (1u << 5) | ((len && in) ? 0u : (1u << 16)));
    mb();
    dbell[d->slot] = 1;
    if (!WAIT((process_events(), ctl_done), 1000)) return -1;
    return (ctl_code == 1 || ctl_code == 13) ? 0 : -ctl_code;
}

/* ---------------- contexts ---------------- */
static u32 *ctx_at(u64 base, int n) { return (u32 *)(base + (u64)n * (u64)ctxsz); }

static void fill_slot(u32 *slot, struct usbdev *d, int entries) {
    slot[0] = ((u32)d->speed << 20) | ((u32)entries << 27);
    slot[1] = (u32)d->port << 16;
}
static void fill_ep0(u32 *ep, struct usbdev *d, int mps) {
    ep[0] = 0;
    ep[1] = (3u << 1) | (4u << 3) | ((u32)mps << 16);
    u64 deq = (u64)d->ep0.t | 1;
    ep[2] = (u32)deq; ep[3] = (u32)(deq >> 32);
    ep[4] = 8;
}

/* ---------------- HID reports ---------------- */
static const u8 hid2sc[0x3A] = {
    0, 0, 0, 0, 0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26,
    0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C,
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,
    0x1C, 0x01, 0x0E, 0x0F, 0x39, 0x0C, 0x0D, 0x1A, 0x1B, 0x2B, 0x2B, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35, 0x3A
};
static void key_emit(int usage, int release) {                  /* HID usage -> PS/2 scancode set 1 */
    int ext = 0, sc = 0;
    if (usage >= 4 && usage < 0x3A) sc = hid2sc[usage];
    else if (usage >= 0x3A && usage <= 0x43) sc = 0x3B + (usage - 0x3A);          /* F1..F10 */
    else if (usage == 0x44) sc = 0x57;
    else if (usage == 0x45) sc = 0x58;
    else {
        ext = 1;
        switch (usage) {
        case 0x49: sc = 0x52; break;  case 0x4A: sc = 0x47; break;  case 0x4B: sc = 0x49; break;
        case 0x4C: sc = 0x53; break;  case 0x4D: sc = 0x4F; break;  case 0x4E: sc = 0x51; break;
        case 0x4F: sc = 0x4D; break;  case 0x50: sc = 0x4B; break;  case 0x51: sc = 0x50; break;
        case 0x52: sc = 0x48; break;  case 0x58: sc = 0x1C; break;
        default: return;
        }
    }
    if (ext) kbd_feed(0xE0);
    kbd_feed((u8)(sc | (release ? 0x80 : 0)));
}
static void queue_report(struct usbdev *d, struct hid *h) {
    ring_push(&h->ring, (u32)h->rbuf, (u32)(h->rbuf >> 32), h->mps, (1u << 10) | (1u << 5) | (1u << 2));
    mb();
    dbell[d->slot] = h->dci;
}

/* ---- minimal HID report descriptor parser: finds relative X / Y and buttons of a mouse ---- */
struct hfield { int rid, page, usage, off, size, sg; };
static u32 hid_bits(const volatile u8 *r, int off, int size) {
    u32 v = 0;
    for (int i = 0; i < size && i < 32; i++) {
        int bit = off + i;
        if (r[bit >> 3] & (1u << (bit & 7))) v |= 1u << i;
    }
    return v;
}
static int hid_sext(u32 v, int size, int sg) {
    if (sg && size < 32 && (v & (1u << (size - 1)))) v |= ~0u << size;
    return (int)v;
}
static int hid_parse_mouse(struct hid *h, const u8 *d, int n) {
    struct hfield f[40]; int nf = 0;
    int ridv[8], pos[8], nr = 0;
    int page = 0, rsize = 0, rcount = 0, rid = 0, lmin = 0;
    int us[16], nu = 0, umin = 0, umax = 0, hasr = 0;
    for (int p = 0; p < n;) {
        u8 b = d[p];
        if (b == 0xFE) { p += 3 + (p + 1 < n ? d[p + 1] : 0); continue; }
        int sz = b & 3; if (sz == 3) sz = 4;
        int type = (b >> 2) & 3, tag = b >> 4;
        int val = 0;
        for (int i = 0; i < sz && p + 1 + i < n; i++) val |= d[p + 1 + i] << (8 * i);
        int sval = val;
        if (sz == 1) sval = (s8)val; else if (sz == 2) sval = (s16)val;
        p += 1 + sz;
        if (type == 1) {                                        /* global */
            if (tag == 0) page = val;
            else if (tag == 1) lmin = sval;
            else if (tag == 7) rsize = val;
            else if (tag == 8) rid = val;
            else if (tag == 9) rcount = val;
        } else if (type == 2) {                                 /* local */
            if (tag == 0) { if (nu < 16) us[nu++] = val; }
            else if (tag == 1) { umin = val; hasr = 1; }
            else if (tag == 2) { umax = val; hasr = 1; }
        } else if (type == 0) {                                 /* main */
            if (tag == 8) {                                     /* Input */
                int k = 0;
                for (; k < nr; k++) if (ridv[k] == rid) break;
                if (k == nr && nr < 8) { ridv[nr] = rid; pos[nr] = 0; nr++; }
                if (k < 8) {
                    for (int i = 0; i < rcount; i++) {
                        int off = pos[k] + i * rsize;
                        if (!(val & 1) && nf < 40) {
                            int u = hasr ? umin + i : (i < nu ? us[i] : (nu ? us[nu - 1] : 0));
                            if (hasr && umin + i > umax) u = 0;
                            if (page == 1 && (u == 0x30 || u == 0x31) && (val & 4)) {
                                f[nf++] = (struct hfield){ rid, page, u, off, rsize, lmin < 0 };
                            } else if (page == 9 && u == 1) {
                                f[nf++] = (struct hfield){ rid, page, u, off, rsize, 0 };
                            }
                        }
                    }
                    pos[k] += rcount * rsize;
                }
            }
            if (tag == 8 || tag == 9 || tag == 11 || tag == 10 || tag == 12) { nu = 0; hasr = 0; umin = umax = 0; }
        }
    }
    int xi = -1, yi = -1, bi = -1;
    for (int i = 0; i < nf; i++) if (f[i].page == 1 && f[i].usage == 0x30) { xi = i; break; }
    if (xi < 0) return 0;
    for (int i = 0; i < nf; i++) {
        if (f[i].rid != f[xi].rid) continue;
        if (f[i].page == 1 && f[i].usage == 0x31 && yi < 0) yi = i;
        if (f[i].page == 9 && bi < 0) bi = i;
    }
    if (yi < 0) return 0;
    h->rid = f[xi].rid; h->lay_ok = 1;
    h->x_off = f[xi].off; h->x_sz = f[xi].size; h->x_sg = f[xi].sg;
    h->y_off = f[yi].off; h->y_sz = f[yi].size; h->y_sg = f[yi].sg;
    h->bt_off = bi >= 0 ? f[bi].off : -1;
    return 1;
}
static void push_mouse_clamped(int btn, int dx, int dy) {
    do {
        int sx = dx > 127 ? 127 : dx < -127 ? -127 : dx;
        int sy = dy > 127 ? 127 : dy < -127 ? -127 : dy;
        input_push_mouse(btn, sx, sy);
        dx -= sx; dy -= sy;
    } while (dx || dy);
}
static void report(struct usbdev *d, struct hid *h) {
    volatile u8 *r = (volatile u8 *)h->rbuf;
    u8 cur[8];
    for (int i = 0; i < 8; i++) cur[i] = r[i];
    if (h->kind == 1 && h->lay_ok) {
        const volatile u8 *p = r;
        if (h->rid) { if (r[0] == h->rid) p = r + 1; else p = 0; }
        if (p) {
            int dx = hid_sext(hid_bits(p, h->x_off, h->x_sz), h->x_sz, h->x_sg);
            int dy = hid_sext(hid_bits(p, h->y_off, h->y_sz), h->y_sz, h->y_sg);
            int bt = h->bt_off >= 0 ? (int)hid_bits(p, h->bt_off, 3) : 0;
            push_mouse_clamped(bt, dx, dy);
        }
    } else if (h->kind == 1) {
        input_push_mouse(cur[0] & 7, (s8)cur[1], (s8)cur[2]);
    } else {
        static const struct { u8 bit, sc, ext; } mod[8] = {
            { 0x01, 0x1D, 0 }, { 0x02, 0x2A, 0 }, { 0x04, 0x38, 0 }, { 0x08, 0x5B, 1 },
            { 0x10, 0x1D, 1 }, { 0x20, 0x36, 0 }, { 0x40, 0x38, 1 }, { 0x80, 0x5C, 1 } };
        for (int i = 0; i < 8; i++) {
            int was = h->prev[0] & mod[i].bit, now = cur[0] & mod[i].bit;
            if (was == now) continue;
            if (mod[i].ext) kbd_feed(0xE0);
            kbd_feed((u8)(mod[i].sc | (now ? 0 : 0x80)));
        }
        for (int i = 2; i < 8; i++) {                       /* released keys */
            if (!h->prev[i]) continue;
            int still = 0;
            for (int j = 2; j < 8; j++) if (cur[j] == h->prev[i]) still = 1;
            if (!still) key_emit(h->prev[i], 1);
        }
        for (int i = 2; i < 8; i++) {                       /* new keys */
            if (cur[i] < 4) continue;
            int had = 0;
            for (int j = 2; j < 8; j++) if (h->prev[j] == cur[i]) had = 1;
            if (!had) key_emit(cur[i], 0);
        }
    }
    for (int i = 0; i < 8; i++) h->prev[i] = cur[i];
    queue_report(d, h);
}

/* ---------------- enumeration ---------------- */
static const char *kind_name(int k) {
    return k == 1 ? "HID mouse" : k == 2 ? "HID keyboard" : k == 3 ? "hub (not supported)" : k == 4 ? "HID keyboard + mouse" : "no driver";
}
static int ilog2(u32 v) { int n = 0; while (v > 1) { v >>= 1; n++; } return n; }

static int setup_device(int port, int speed) {
    if (ndev >= MAXDEV) return -1;
    struct usbdev *d = &devs[ndev];
    memset(d, 0, sizeof *d);
    d->port = port; d->speed = speed;
    d->in_ctx = pmm_alloc(); d->out_ctx = pmm_alloc(); d->buf = pmm_alloc();
    u64 r0 = pmm_alloc();
    if (!d->in_ctx || !d->out_ctx || !d->buf || !r0) return -1;
    ring_init(&d->ep0, r0);

    int rc = command(0, 0, 9u << 10);                       /* Enable Slot */
    if (rc != 1) { ls("usb: port "); ld((u32)port); ls(": enable slot failed, code "); ld((u32)rc); lend(); return -1; }
    d->slot = cmd_slot;
    dcbaa[d->slot] = d->out_ctx;

    int mps = speed == 4 ? 512 : speed == 3 ? 64 : 8;       /* LS/FS start with 8, fixed up below */
    u32 *ic = (u32 *)d->in_ctx;
    ic[1] = 3;                                              /* add slot + ep0 */
    fill_slot(ctx_at(d->in_ctx, 1), d, 1);
    fill_ep0(ctx_at(d->in_ctx, 2), d, mps);
    rc = command((u32)d->in_ctx, (u32)(d->in_ctx >> 32), (11u << 10) | ((u32)d->slot << 24));   /* Address Device */
    if (rc != 1) { ls("usb: port "); ld((u32)port); ls(": address device failed, code "); ld((u32)rc); lend(); return -1; }
    udelay(10000);

    volatile u8 *b = (volatile u8 *)d->buf;
    if (control(d, 0x80, 6, 0x0100, 0, 8, 1) < 0) { ls("usb: port "); ld((u32)port); ls(": no answer to GET_DESCRIPTOR"); lend(); return -1; }
    int real = speed == 4 ? (1 << b[7]) : b[7];
    if (real >= 8 && real != mps && speed != 4) {           /* full-speed device with a bigger ep0 packet size */
        memset((void *)d->in_ctx, 0, 4096);
        ic[1] = 2;                                          /* ep0 only */
        fill_ep0(ctx_at(d->in_ctx, 2), d, real);
        command((u32)d->in_ctx, (u32)(d->in_ctx >> 32), (13u << 10) | ((u32)d->slot << 24));   /* Evaluate Context */
    }
    if (control(d, 0x80, 6, 0x0100, 0, 18, 1) < 0) { ls("usb: port "); ld((u32)port); ls(": cannot read the device descriptor"); lend(); return -1; }
    d->cls = b[4]; d->vid = (u16)(b[8] | (b[9] << 8)); d->pid = (u16)(b[10] | (b[11] << 8));
    ndev++;
    if (d->cls == 9) d->kind = 3;

    ls("usb: port "); ld((u32)port); ls(": device "); lx(d->vid, 4); lc(':'); lx(d->pid, 4);
    ls(speed == 1 ? " full-speed" : speed == 2 ? " low-speed" : speed == 3 ? " high-speed" : " super-speed");

    /* configuration descriptor: collect the HID boot interfaces and their interrupt IN endpoints */
    if (control(d, 0x80, 6, 0x0200, 0, 9, 1) < 0) { ls(" - no configuration descriptor"); lend(); return 0; }
    int total = b[2] | (b[3] << 8), cfgval = b[5];
    if (total > 1000) total = 1000;
    if (total < 9 || control(d, 0x80, 6, 0x0200, 0, (u16)total, 1) < 0) { ls(" - cannot read the configuration"); lend(); return 0; }
    int ifn = -1, want = 0, got = 0, ifcount = 0, hlen = 0;
    for (int p = 0; p + 2 <= total && b[p]; p += b[p]) {
        if (b[p + 1] == 4 && b[p] >= 9) {
            ifn = b[p + 2]; want = 0; got = 0; hlen = 0; ifcount++;
            if (b[p + 5] == 3 && b[p + 6] == 1 && (b[p + 7] == 1 || b[p + 7] == 2)) want = b[p + 7];
            else if (b[p + 5] == 3 && b[p + 6] == 0 && b[p + 7] == 2) want = 2;      /* non-boot mouse: report descriptor decides */
            if (!d->cls || d->cls == 0xEF) d->cls = b[p + 5];
            if (b[p + 5] == 3 && !want) { ls(", HID interface "); ld((u32)ifn); ls(" without boot protocol (sub "); lx(b[p + 6], 2); ls(" proto "); lx(b[p + 7], 2); ls(") skipped"); }
        } else if (b[p + 1] == 0x21 && b[p] >= 9) {
            hlen = b[p + 7] | (b[p + 8] << 8);
        } else if (b[p + 1] == 5 && want && !got && d->nh < 2 && (b[p + 2] & 0x80) && (b[p + 3] & 3) == 3) {
            struct hid *h = &d->h[d->nh++];
            h->kind = want == 2 ? 1 : 2;
            h->iface = (u8)ifn; h->dlen = (u16)(hlen > 1000 ? 1000 : hlen); h->lay_ok = 0; h->rid = 0;
            h->dci = (u8)((b[p + 2] & 15) * 2 + 1);
            h->epmps = b[p + 4] | (b[p + 5] << 8); h->epint = b[p + 6];
            h->mps = (u8)(h->epmps > 64 ? 64 : h->epmps < 4 ? 4 : h->epmps);
            got = 1;
        }
    }
    if (d->kind == 3 || !d->nh) {
        ls(", "); ld((u32)ifcount); ls(" interface(s), class "); lx(d->cls, 2); ls(" - "); ls(kind_name(d->kind)); lend();
        return 0;
    }
    d->kind = d->nh == 2 ? 4 : d->h[0].kind;

    if (control(d, 0x00, 9, (u16)cfgval, 0, 0, 0) < 0) { ls(", SET_CONFIGURATION failed"); lend(); d->kind = 0; d->nh = 0; return 0; }
    u32 add = 1;
    int maxdci = 0;
    memset((void *)d->in_ctx, 0, 4096);
    for (int k = 0; k < d->nh; k++) {
        struct hid *h = &d->h[k];
        if (h->kind == 1 && h->dlen >= 4 && control(d, 0x81, 6, 0x2200, h->iface, h->dlen, 1) == 0) {
            if (hid_parse_mouse(h, (const u8 *)d->buf, h->dlen)) {
                ls(", report-protocol mouse (X "); ld((u32)h->x_sz); ls(" bit, Y "); ld((u32)h->y_sz); ls(" bit, id "); ld((u32)h->rid); lc(')');
            }
        }
        if (!h->lay_ok) control(d, 0x21, 11, 0, h->iface, 0, 0);            /* SET_PROTOCOL: boot protocol */
        control(d, 0x21, 10, 0, h->iface, 0, 0);            /* SET_IDLE: only report changes */
        u64 rp = pmm_alloc();
        if (!rp) { d->nh = k; break; }
        ring_init(&h->ring, rp);
        h->rbuf = d->buf + 2048 + (u64)k * 256;
        add |= 1u << h->dci;
        if (h->dci > maxdci) maxdci = h->dci;
        u32 *ep = ctx_at(d->in_ctx, h->dci + 1);
        int interval = (speed == 3 || speed == 4) ? (h->epint ? h->epint - 1 : 0) : ilog2((u32)(h->epint ? h->epint : 1) * 8);
        if (interval < 3 && speed < 3) interval = 3;
        if (interval > 10) interval = 10;
        ep[0] = (u32)interval << 16;
        ep[1] = (3u << 1) | (7u << 3) | ((u32)h->epmps << 16);       /* interrupt IN */
        u64 deq = (u64)h->ring.t | 1;
        ep[2] = (u32)deq; ep[3] = (u32)(deq >> 32);
        ep[4] = (u32)h->mps | ((u32)h->mps << 16);
    }
    ic[1] = add;
    fill_slot(ctx_at(d->in_ctx, 1), d, maxdci);
    rc = command((u32)d->in_ctx, (u32)(d->in_ctx >> 32), (12u << 10) | ((u32)d->slot << 24));      /* Configure Endpoint */
    if (rc != 1) { ls(", configure endpoint failed, code "); ld((u32)rc); lend(); d->kind = 0; d->nh = 0; return 0; }

    ls(" - "); ls(kind_name(d->kind)); lend();
    for (int k = 0; k < d->nh; k++) {
        memset((void *)d->h[k].rbuf, 0, 64);
        queue_report(d, &d->h[k]);
    }
    return 0;
}

static volatile u32 *portsc(int n) { return &op[0x400 / 4 + (n - 1) * 4]; }
#define PORT_KEEP 0x0E00C3E1u                               /* bits that can be written back unchanged */

static int port_scan(int n, u32 *handled) {
    u32 sc = rd32(portsc(n));
    if (!(sc & 1)) return 0;                                /* nothing connected */
    if (*handled & (1u << n)) return 0;
    *handled |= 1u << n;
    *portsc(n) = (sc & PORT_KEEP) | (sc & 0x00FE0000u);     /* acknowledge change bits */
    sc = rd32(portsc(n));
    if (!(sc & 2)) {                                        /* not enabled yet: reset the port */
        *portsc(n) = (sc & PORT_KEEP) | 0x10;
        WAIT((rd32(portsc(n)) & (1u << 21)) != 0, 300);
        sc = rd32(portsc(n));
        *portsc(n) = (sc & PORT_KEEP) | (1u << 21);
        udelay(20000);
        sc = rd32(portsc(n));
    }
    if (!(sc & 2)) {
        ls("usb: port "); ld((u32)n); ls(": device present but port did not enable (PORTSC="); lx(sc, 8); ls(")"); lend();
        return 0;
    }
    return setup_device(n, (int)((sc >> 10) & 15)) == 0;
}

/* ---------------- controller bring-up ---------------- */
static int xhci_init(int b, int d, int f) {
    u32 id = pci_rd(b, d, f, 0);
    u32 bar0 = pci_rd(b, d, f, 0x10);
    if (bar0 & 1) { klog("usb: xHCI BAR0 is an I/O port range, unsupported\n"); return -1; }
    u64 base = bar0 & ~0xFULL;
    if (((bar0 >> 1) & 3) == 2) base |= (u64)pci_rd(b, d, f, 0x14) << 32;
    ls("usb: xHCI "); lx(id & 0xFFFF, 4); lc(':'); lx(id >> 16, 4); ls(" at "); lx((u32)b, 2); lc(':'); lx((u32)d, 2); lc('.'); ld((u32)f);
    ls(", MMIO "); if (base >> 32) lx((u32)(base >> 32), 3); lx((u32)base, 8); lend();
    void *vb = base ? map_mmio(base) : 0;
    if (!vb) { klog("usb: cannot map the controller registers\n"); return -1; }
    base = (u64)vb;
    pci_wr(b, d, f, 4, (pci_rd(b, d, f, 4) & 0xFFFF) | 6);  /* memory space + bus master */

    capb = (volatile u8 *)base;
    u32 caplen = capb[0];
    u32 hcs1 = *(volatile u32 *)(base + 4), hcs2 = *(volatile u32 *)(base + 8), hcc = *(volatile u32 *)(base + 0x10);
    u32 dboff = *(volatile u32 *)(base + 0x14) & ~3u, rtsoff = *(volatile u32 *)(base + 0x18) & ~0x1Fu;
    op = (volatile u32 *)(base + caplen); rt = (volatile u32 *)(base + rtsoff); dbell = (volatile u32 *)(base + dboff);
    maxslots = (int)(hcs1 & 0xFF); maxports = (int)(hcs1 >> 24);
    ctxsz = (hcc & 4) ? 64 : 32;
    ls("usb: version "); lx(*(volatile u32 *)base >> 16, 4); ls(", "); ld((u32)maxports); ls(" ports, "); ld((u32)maxslots); ls(" slots"); lend();

    /* Intel chipsets (Panther/Lynx Point, ...) route the USB 2 ports to EHCI until the OS asks for xHCI */
    if ((id & 0xFFFF) == 0x8086) {
        u32 dev = id >> 16;
        if (dev == 0x1E31 || dev == 0x8C31 || dev == 0x9C31 || dev == 0x8CB1 || dev == 0x9CB1) {
            pci_wr(b, d, f, 0xD0, pci_rd(b, d, f, 0xD4));   /* XUSB2PR <- XUSB2PRM */
            pci_wr(b, d, f, 0xD8, pci_rd(b, d, f, 0xDC));   /* USB3_PSSEN <- USB3PRM */
            klog("usb: Intel chipset: ports switched from EHCI to xHCI\n");
        }
    }
    /* take the controller over from the BIOS (legacy support capability) */
    for (u32 off = (hcc >> 16) * 4; off; ) {
        u32 cap = *(volatile u32 *)(base + off);
        if ((cap & 0xFF) == 1) {
            if (cap & (1u << 16)) {
                *(volatile u32 *)(base + off) = cap | (1u << 24);
                if (!WAIT(!(*(volatile u32 *)(base + off) & (1u << 16)), 1000)) klog("usb: BIOS did not release the controller\n");
            }
            u32 v = *(volatile u32 *)(base + off + 4);
            *(volatile u32 *)(base + off + 4) = (v & ((3u << 1) | (0xFFu << 5) | (7u << 17))) | (7u << 29);
        }
        u32 nx = (cap >> 8) & 0xFF;
        if (!nx) break;
        off += nx * 4;
    }

    /* reset */
    op[0] = rd32(&op[0]) & ~1u;
    if (!WAIT(rd32(&op[1]) & 1, 200)) klog("usb: controller did not halt\n");
    op[0] = rd32(&op[0]) | 2;
    if (!WAIT(!(rd32(&op[0]) & 2), 500) || !WAIT(!(rd32(&op[1]) & (1u << 11)), 500)) { klog("usb: controller reset failed\n"); return -1; }

    if (maxslots > 32) maxslots = 32;
    op[14] = (u32)maxslots;                                 /* CONFIG */
    u64 dc = pmm_alloc(), cr = pmm_alloc(), er = pmm_alloc(), erst = pmm_alloc();
    if (!dc || !cr || !er || !erst) return -1;
    dcbaa = (u64 *)dc;
    u32 nsp = ((hcs2 >> 21) & 0x1F) << 5 | ((hcs2 >> 27) & 0x1F);
    if (nsp) {
        u64 arr = pmm_alloc();
        if (!arr || nsp > 500) return -1;
        for (u32 i = 0; i < nsp; i++) { u64 pg = pmm_alloc(); if (!pg) return -1; ((u64 *)arr)[i] = pg; }
        dcbaa[0] = arr;
    }
    wr64(&op[12], dc);                                      /* DCBAAP */
    ring_init(&cmdr, cr);
    wr64(&op[6], cr | 1);                                   /* CRCR: ring + cycle state */
    evr = (struct trb *)er; evr_phys = er; ev_deq = 0; ev_cyc = 1;
    ((u32 *)erst)[0] = (u32)er; ((u32 *)erst)[1] = (u32)(er >> 32); ((u32 *)erst)[2] = RING_N;
    rt[10] = 1;                                             /* ERSTSZ */
    wr64(&rt[14], er);                                      /* ERDP */
    wr64(&rt[12], erst);                                    /* ERSTBA */
    op[0] = rd32(&op[0]) | 1;                               /* run */
    if (!WAIT(!(rd32(&op[1]) & 1), 200)) { klog("usb: controller did not start\n"); return -1; }

    /* find devices (give slow ones, and the ports just switched from EHCI, up to ~1.5 s) */
    u32 handled = 0;
    int found = 0;
    for (int round = 0; round < 15; round++) {
        for (int n = 1; n <= maxports && n < 32; n++) found += port_scan(n, &handled);
        if (found && round >= 2) break;
        udelay(100000);
    }
    if (!ndev) klog("usb: no devices found on the xHCI root ports\n");
    usb_live = 1;
    return 0;
}

void usb_init(void) {
    int count = 0, done = 0;
    for (int b = 0; b < 256 && !done; b++)
        for (int d = 0; d < 32 && !done; d++) {
            if ((pci_rd(b, d, 0, 0) & 0xFFFF) == 0xFFFF) continue;
            int multi = (pci_rd(b, d, 0, 0x0C) >> 16) & 0x80;
            for (int f = 0; f < (multi ? 8 : 1); f++) {
                if ((pci_rd(b, d, f, 0) & 0xFFFF) == 0xFFFF) continue;
                if ((pci_rd(b, d, f, 8) >> 8) != 0x0C0330) continue;        /* serial bus / USB / xHCI */
                if (!count++) { xhci_init(b, d, f); }
            }
        }
    if (!count) klog("usb: no xHCI controller found (EHCI/OHCI/UHCI are not supported)\n");
}

/* for `lsusb`: one record per device found at boot */
struct usbinfo { u16 vid, pid; u8 cls, speed, port, kind; };
s64 usb_info(u64 index, u64 uout) {
    if (index >= (u64)ndev) return 0;
    struct usbdev *d = &devs[index];
    struct usbinfo i = { d->vid, d->pid, d->cls, (u8)d->speed, (u8)d->port, (u8)d->kind };
    return copy_to_user(uout, &i, sizeof i) < 0 ? -EFAULT : 1;
}
