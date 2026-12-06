/* kernel.c - protokernel 3.x: console, serial, helpers and the boot sequence
 *
 *  - console: VBE framebuffer (8x16 BIOS font) or VGA text fallback, with an ANSI/VT100
 *    subset (colours, cursor movement, erase) so normal terminal programs work
 *  - COM1 serial mirror of everything printed
 *  - kmain(): brings up memory, filesystem, tty, processes and starts /bin/init
 */
#include "kernel.h"

/* ---------- basic freestanding helpers (no libc) ---------- */
void *memset(void *d, int c, u64 n) {
    void *r = d;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return r;
}
void *memcpy(void *d, const void *s, u64 n) {
    void *r = d;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}
void *memmove(void *d, const void *s, u64 n) {
    u8 *a = d; const u8 *b = s;
    if (a < b) { while (n--) *a++ = *b++; }
    else       { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
int memcmp(const void *a, const void *b, u64 n) {
    const u8 *x = a, *y = b;
    while (n--) { if (*x != *y) return *x - *y; x++; y++; }
    return 0;
}
u64 strlen(const char *s) { u64 n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (u8)*a - (u8)*b;
}
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) { } return r; }

/* ---------- information from the boot loader (stage2.asm) ---------- */
struct bootinfo {
    u32 magic;              /* 'PRK1' = graphics mode active */
    u32 fb;
    u16 pitch, w, h;
    u8  bpp;
} __attribute__((packed));
#define BOOTINFO ((volatile struct bootinfo *)0x9000)
#define BOOT_GFX 0x314B5250u
#define FONT     ((const u8 *)0x8000)      /* 256 characters x 16 bytes */
#define BOOTLOG_LEN (*(volatile u16 *)(0x9000 + 18))  /* stage 2 log: length */
#define BOOTLOG     ((const volatile char *)0x9600)   /*              buffer */

/* ---------- console ---------- */
#define VGA      ((volatile u16 *)0xB8000)
#define MAXCOLS  240                       /* 1920 / 8  */
#define MAXROWS  75                        /* 1200 / 16 */

int gfx;
int cols = 80, rows = 25;
u32 scr_w, scr_h;
u8  color = 0x07;                          /* VGA attribute: bg<<4 | fg */
static volatile u32 *fb;
static u32 pitch32;
static int cur_x, cur_y;
static int cur_dx = -1, cur_dy = -1;       /* cell where the cursor is drawn */

static u16 shadow[MAXCOLS * MAXROWS];      /* what the screen should show */
static u16 drawn[MAXCOLS * MAXROWS];       /* what is actually drawn */

/* kernel message buffer, readable as /dev/kmsg (the "dmesg" of this kernel) */
#define KMSG_SIZE 16384
int kmsg_enabled;
char kmsg_buf[KMSG_SIZE];
u64 kmsg_len;

static const u32 pal[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF
};

static void draw_cell(int x, int y, u16 cell) {
    u8 ch = cell & 0xFF, at = cell >> 8;
    u32 fgc = pal[at & 15], bgc = pal[at >> 4];
    const u8 *g = FONT + ch * 16;
    volatile u32 *dst = fb + (u64)(y * 16) * pitch32 + (u64)(x * 8);
    for (int r = 0; r < 16; r++) {
        u8 b = g[r];
        for (int c = 0; c < 8; c++) dst[c] = (b & (0x80 >> c)) ? fgc : bgc;
        dst += pitch32;
    }
}

static void flush(void) {
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < cols; x++) {
            int i = y * cols + x;
            if (shadow[i] != drawn[i]) { draw_cell(x, y, shadow[i]); drawn[i] = shadow[i]; }
        }
}

static void cursor_update(void) {
    if (!gfx) {
        u16 pos = (u16)(cur_y * cols + cur_x);
        outb(0x3D4, 14); outb(0x3D5, (u8)(pos >> 8));
        outb(0x3D4, 15); outb(0x3D5, (u8)(pos & 0xFF));
        return;
    }
    if (cur_dx >= 0) {                      /* erase the old cursor */
        int o = cur_dy * cols + cur_dx;
        draw_cell(cur_dx, cur_dy, shadow[o]);
        drawn[o] = shadow[o];
    }
    int i = cur_y * cols + cur_x;
    u16 c = shadow[i];
    u8 at = c >> 8;
    at = (u8)((at << 4) | (at >> 4));       /* swap fg and bg */
    draw_cell(cur_x, cur_y, (u16)((at << 8) | (c & 0xFF)));
    drawn[i] = 0xFFFF;                      /* repaint normally on the next flush */
    cur_dx = cur_x; cur_dy = cur_y;
}

static void erase_range(int a, int b) {     /* blank the cells [a, b) in the current colours */
    u16 v = (u16)((color << 8) | ' ');
    for (int i = a; i < b; i++) {
        if (gfx) {
            if (shadow[i] != v || drawn[i] != v) {
                shadow[i] = v; draw_cell(i % cols, i / cols, v); drawn[i] = v;
            }
        } else {
            VGA[i] = v;
        }
    }
}

static void clear_screen(void) {
    erase_range(0, cols * rows);
    cur_x = cur_y = 0;
    cursor_update();
}

static void scroll(void) {
    u16 blank = (u16)((color << 8) | ' ');
    if (gfx) {
        memmove(shadow, shadow + cols, (u64)(rows - 1) * cols * 2);
        for (int i = (rows - 1) * cols; i < rows * cols; i++) shadow[i] = blank;
        flush();
    } else {
        for (int i = 0; i < (rows - 1) * cols; i++) VGA[i] = VGA[i + cols];
        for (int i = (rows - 1) * cols; i < rows * cols; i++) VGA[i] = blank;
    }
    cur_y = rows - 1;
}

static void put_cell(int x, int y, u8 ch) {
    u16 v = (u16)((color << 8) | ch);
    if (gfx) {
        shadow[y * cols + x] = v;
        draw_cell(x, y, v);
        drawn[y * cols + x] = v;
    } else {
        VGA[y * cols + x] = v;
    }
}

static void console_init(void) {
    volatile struct bootinfo *b = BOOTINFO;
    if (b->magic == BOOT_GFX && b->bpp == 32 && b->w >= 640 && b->h >= 400) {
        gfx = 1;
        fb = (volatile u32 *)(u64)b->fb;
        pitch32 = b->pitch / 4;
        scr_w = b->w; scr_h = b->h;
        cols = b->w / 8;  if (cols > MAXCOLS) cols = MAXCOLS;
        rows = b->h / 16; if (rows > MAXROWS) rows = MAXROWS;
        for (int i = 0; i < MAXCOLS * MAXROWS; i++) drawn[i] = 0xFFFF;
    }
}

/* ---------- serial port (COM1, mirrors the console) ---------- */
static void serial_init(void) {
    outb(0x3F9, 0x00);
    outb(0x3FB, 0x80);
    outb(0x3F8, 0x03); outb(0x3F9, 0x00);   /* 38400 baud */
    outb(0x3FB, 0x03);
    outb(0x3FA, 0xC7);
    outb(0x3FC, 0x0B);
}

static void serial_putc(char c) {
    int t = 100000;
    while (!(inb(0x3FD) & 0x20) && --t) { }
    outb(0x3F8, (u8)c);
}

/* ---------- ANSI / VT100 subset ----------
 * ESC[<n>m colours   ESC[<r>;<c>H move   ESC[nA/B/C/D cursor   ESC[nG column
 * ESC[nJ / ESC[nK erase   ESC]...BEL (window title) is swallowed */
static int ans_state;                       /* 0 text, 1 ESC, 2 CSI, 3 OSC, 4 OSC+ESC */
static int ans_p[8], ans_n;
static u8  sgr_fg = 7, sgr_bg = 0, sgr_bold, sgr_rev;
static const u8 ansi2vga[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };

static void sgr_apply(void) {
    u8 fgc = (u8)(sgr_fg | (sgr_bold ? 8 : 0)), bgc = sgr_bg;
    if (sgr_rev) { u8 t = fgc & 7; fgc = (u8)(bgc | (sgr_bold ? 8 : 0)); bgc = t; }
    color = (u8)((bgc << 4) | fgc);
}

static void sgr_param(int v) {
    if (v == 0)  { sgr_fg = 7; sgr_bg = 0; sgr_bold = 0; sgr_rev = 0; }
    else if (v == 1)  sgr_bold = 1;
    else if (v == 22) sgr_bold = 0;
    else if (v == 7)  sgr_rev = 1;
    else if (v == 27) sgr_rev = 0;
    else if (v >= 30 && v <= 37)   sgr_fg = ansi2vga[v - 30];
    else if (v == 39)              sgr_fg = 7;
    else if (v >= 40 && v <= 47)   sgr_bg = ansi2vga[v - 40];
    else if (v == 49)              sgr_bg = 0;
    else if (v >= 90 && v <= 97)   { sgr_fg = ansi2vga[v - 90]; sgr_bold = 1; }
    else if (v >= 100 && v <= 107) sgr_bg = ansi2vga[v - 100];
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void csi_dispatch(char f) {
    int p0 = ans_p[0], p1 = ans_p[1];
    int n = p0 > 0 ? p0 : 1;
    switch (f) {
    case 'm':
        for (int i = 0; i <= ans_n; i++) sgr_param(ans_p[i]);
        sgr_apply();
        break;
    case 'A': cur_y = clampi(cur_y - n, 0, rows - 1); break;
    case 'B': cur_y = clampi(cur_y + n, 0, rows - 1); break;
    case 'C': cur_x = clampi(cur_x + n, 0, cols - 1); break;
    case 'D': cur_x = clampi(cur_x - n, 0, cols - 1); break;
    case 'G': cur_x = clampi(n - 1, 0, cols - 1); break;
    case 'H': case 'f':
        cur_y = clampi((p0 > 0 ? p0 : 1) - 1, 0, rows - 1);
        cur_x = clampi((p1 > 0 ? p1 : 1) - 1, 0, cols - 1);
        break;
    case 'J': {
        int here = cur_y * cols + cur_x;
        if (p0 == 0) erase_range(here, cols * rows);
        else if (p0 == 1) erase_range(0, here + 1);
        else erase_range(0, cols * rows);
        break;
    }
    case 'K': {
        int row = cur_y * cols, here = row + cur_x;
        if (p0 == 0) erase_range(here, row + cols);
        else if (p0 == 1) erase_range(row, here + 1);
        else erase_range(row, row + cols);
        break;
    }
    }
}

static int console_on = 1;

void console_set_enabled(int on) {
    console_on = on;
    if (on && gfx) {                            /* the screen was used by someone else: repaint everything */
        ans_state = 0;
        for (int i = 0; i < MAXCOLS * MAXROWS; i++) drawn[i] = 0xFFFF;
        cur_dx = cur_dy = -1;
        flush();
        cursor_update();
    }
}

void console_fbinfo(u64 *phys, u32 *w, u32 *h, u32 *pitch, u32 *bpp) {
    volatile struct bootinfo *b = BOOTINFO;
    if (b->magic != BOOT_GFX) { *phys = 0; *w = *h = *pitch = *bpp = 0; return; }
    *phys = b->fb; *w = b->w; *h = b->h; *pitch = b->pitch; *bpp = b->bpp;
}

void putc(char c) {
    if (kmsg_enabled && kmsg_len < KMSG_SIZE) kmsg_buf[kmsg_len++] = c;
    if (c == '\n') serial_putc('\r');
    if (c != '\r' || ans_state == 0) serial_putc(c);
    if (!console_on) return;                    /* a graphical program owns the screen */

    switch (ans_state) {
    case 1:
        if (c == '[') { ans_state = 2; ans_n = 0; for (int i = 0; i < 8; i++) ans_p[i] = 0; }
        else if (c == ']') ans_state = 3;
        else ans_state = 0;
        return;
    case 2:
        if (c >= '0' && c <= '9') { ans_p[ans_n] = ans_p[ans_n] * 10 + (c - '0'); return; }
        if (c == ';') { if (ans_n < 7) ans_n++; return; }
        if (c == '?' || c == '>' || c == '=' || (c >= 0x20 && c <= 0x2F)) return;
        ans_state = 0;
        if (c >= 0x40 && c <= 0x7E) { csi_dispatch(c); cursor_update(); }
        return;
    case 3:
        if (c == 7) ans_state = 0; else if (c == 27) ans_state = 4;
        return;
    case 4:
        ans_state = 0;
        return;
    }

    if (c == 27) { ans_state = 1; return; }
    if (c == '\f') { clear_screen(); return; }
    if (c == '\n') { cur_x = 0; cur_y++; }
    else if (c == '\r') cur_x = 0;
    else if (c == '\b') { if (cur_x > 0) cur_x--; }
    else if (c == '\t') {
        cur_x = (cur_x + 8) & ~7;
        if (cur_x >= cols) { cur_x = 0; cur_y++; }
    } else if ((u8)c >= 32 || (u8)c >= 128) {
        put_cell(cur_x, cur_y, (u8)c);
        if (++cur_x >= cols) { cur_x = 0; cur_y++; }
    } else {
        return;                             /* other control characters: ignored */
    }
    if (cur_y >= rows) scroll();
    cursor_update();
}

void puts(const char *s) { while (*s) putc(*s++); }

void put_dec(u64 v) {
    char t[21]; int n = 0;
    if (!v) { putc('0'); return; }
    while (v) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n) putc(t[--n]);
}

void put_hex(u64 v) {
    puts("0x");
    int started = 0;
    for (int i = 60; i >= 0; i -= 4) {
        int d = (int)((v >> i) & 15);
        if (d || started || i == 0) { putc("0123456789abcdef"[d]); started = 1; }
    }
}

void klog(const char *s) {
    color = 0x0B; puts("[kernel] "); sgr_apply();
    puts(s);
}

void kpanic(const char *msg) {
    color = 0x0C;
    puts("\n*** KERNEL PANIC: ");
    puts(msg);
    puts("\n");
    for (;;) __asm__ volatile("cli; hlt");
}

static void replay_bootlog(void) {          /* lines written by boot.asm + stage2 */
    u16 n = BOOTLOG_LEN;
    if (n > 2000) n = 2000;
    for (u16 i = 0; i < n; i++) putc(BOOTLOG[i]);
}

extern char __bss_start[], __bss_end[], __image_end[];

static void log_mb(const char *what, u64 pages) {
    klog(what); put_dec(pages * PAGE_SIZE >> 20); puts(" MB\n");
}

void kmain(void) {
    serial_init();
    console_init();
    clear_screen();
    kmsg_enabled = 1;
    replay_bootlog();

    klog("64-bit long mode active, kernel " KVERSION "\n");
    klog("image ends at "); put_hex((u64)__image_end);
    puts(", .bss "); put_dec((u64)(__bss_end - __bss_start) >> 10); puts(" KB cleared\n");
    klog("serial port COM1 ready (38400 baud, 8N1)\n");
    if (gfx) {
        klog("console: framebuffer ");
        put_dec(scr_w); putc('x'); put_dec(scr_h); puts("x32, ");
        put_dec((u64)cols); putc('x'); put_dec((u64)rows); puts(" characters, ANSI colours\n");
    } else {
        klog("console: VGA text mode 80x25\n");
    }

    arch_init();
    klog("GDT + TSS + IDT loaded, PIC remapped, PIT 100 Hz, SYSCALL/SYSRET enabled\n");
    syscall_init();
    pmm_init();
    log_mb("physical memory: ", pmm_total_pages());
    heap_init();
    klog("kernel heap ready\n");
    fs_init();
    fs_load_initrd();
    klog("RAM filesystem: "); put_dec((u64)fs_count_used()); puts(" nodes in use\n");
    tty_init();
    pat_init();
    input_init();
    klog("input: PS/2 mouse (IRQ 12), /dev/input, /dev/fb0\n");
    klog("tty: PS/2 keyboard (IRQ 1), line discipline, termios\n");
    proc_init();
    klog("process manager ready\n");
    klog("starting /bin/init\n");
    int ir = proc_spawn_init("/bin/init");
    if (ir < 0) {
        puts("[kernel] proc_spawn_init returned "); put_dec((u64)(-ir)); puts(" (negative errno)\n");
        kpanic("cannot start /bin/init");
    }
    usb_init();                                             /* after init is loaded; interrupts are still off */
    net_init();
    kmsg_enabled = 0;
    sched();
    kpanic("scheduler returned");
}
