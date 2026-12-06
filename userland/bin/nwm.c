/* nwm - Neutron Window Manager  (part of the Neutron Desktop Environment)
 *
 * Takes over the screen (/dev/fb0), keyboard and mouse (/dev/input).
 * Mac OS X (Aqua) style desktop: menu bar on top, dock at the bottom, desktop icons, overlapping windows
 * with traffic-light buttons and soft shadows, and built-in applications:
 *   Terminal (runs /bin/nsh on a pseudo terminal), Files, Notepad, Processes, System, About.
 * Redraws only changed pixels (framebuffer is mapped write-combining by the kernel). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <signal.h>
#include <dirent.h>
#include <termios.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "../font8x16.h"
#include "../npk.h"

#define NWM_VERSION "0.7.6"

typedef unsigned u32;
typedef unsigned char u8;
typedef unsigned short u16;

struct fb_info { unsigned width, height, pitch, bpp; unsigned long size; };
struct input_event { unsigned char type, a, code, pad; short dx, dy; };
#define FB_GETINFO 0x4600
#define FB_MAP     0x4601
#define INPUT_GRAB 0x4900
#define PTY_CLAIM   0x5430
#define PTY_RELEASE 0x5431
#define TIOCSWINSZ  0x5414
#define TIOCSPGRP   0x5410
#define USER_FB     0x8090000000UL

/* ---- colours (Aqua-like: light grey surfaces, blue selection) ---- */
#define C_FACE    0xECECEC
#define C_WHITE   0xFFFFFF
#define C_BLACK   0x000000
#define C_LIGHT   0xFFFFFF
#define C_DARK    0x8E8E8E
#define C_NAVY    0x3B7BE0
#define C_TEXTBG  0xFFFFFF

static const u32 vga_pal[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF
};
static const u8 ansi2vga[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };

static u32 *fb, *scene, *shown;
static int W, H, pitch;
static int fb_fd = -1, in_fd = -1;

/* ================= drawing ================= */
static int cx0, cy0, cx1, cy1;                                   /* clip rectangle [cx0,cx1) x [cy0,cy1) */
static void set_clip(int x, int y, int w, int h) {
    cx0 = x < 0 ? 0 : x; cy0 = y < 0 ? 0 : y;
    cx1 = x + w > W ? W : x + w; cy1 = y + h > H ? H : y + h;
}
static void fill(int x, int y, int w, int h, u32 c) {
    int x1 = x + w, y1 = y + h;
    if (x < cx0) x = cx0;
    if (y < cy0) y = cy0;
    if (x1 > cx1) x1 = cx1;
    if (y1 > cy1) y1 = cy1;
    if (x1 <= x || y1 <= y) return;
    for (int j = y; j < y1; j++) {
        u32 *p = scene + (size_t)j * W + x;
        long n = x1 - x;
        __asm__ volatile("rep stosl" : "+D"(p), "+c"(n) : "a"(c) : "memory");
    }
}
static void glyph(int x, int y, unsigned char ch, u32 fg) {
    const unsigned char *g = font8x16 + ch * 16;
    for (int r = 0; r < 16; r++) {
        int yy = y + r;
        if (yy < cy0 || yy >= cy1) continue;
        unsigned char bits = g[r];
        if (!bits) continue;
        u32 *row = scene + (size_t)yy * W;
        for (int b = 0; b < 8; b++)
            if ((bits & (0x80 >> b)) && x + b >= cx0 && x + b < cx1) row[x + b] = fg;
    }
}
static void text(int x, int y, const char *s, u32 c) { for (; *s; s++, x += 8) glyph(x, y, (unsigned char)*s, c); }
static u32 lerp(u32 a, u32 b, int t, int n) {
    if (n <= 0) return a;
    int r = (int)((a >> 16 & 255) * (u32)(n - t) + (b >> 16 & 255) * (u32)t) / n;
    int g = (int)((a >> 8 & 255) * (u32)(n - t) + (b >> 8 & 255) * (u32)t) / n;
    int l = (int)((a & 255) * (u32)(n - t) + (b & 255) * (u32)t) / n;
    return (u32)(r << 16 | g << 8 | l);
}
static void hspan(int x, int y, int w, u32 c, int a) {           /* horizontal span, alpha 0..255 */
    if (y < cy0 || y >= cy1) return;
    int x1 = x + w;
    if (x < cx0) x = cx0;
    if (x1 > cx1) x1 = cx1;
    if (x1 <= x) return;
    u32 *p = scene + (size_t)y * W + x;
    if (a >= 255) { long n = x1 - x; __asm__ volatile("rep stosl" : "+D"(p), "+c"(n) : "a"(c) : "memory"); return; }
    int cr = (int)(c >> 16 & 255), cg = (int)(c >> 8 & 255), cb = (int)(c & 255), ia = 255 - a;
    for (; x < x1; x++, p++) {
        u32 d = *p;
        int r = ((int)(d >> 16 & 255) * ia + cr * a) / 255, g = ((int)(d >> 8 & 255) * ia + cg * a) / 255, b = ((int)(d & 255) * ia + cb * a) / 255;
        *p = (u32)(r << 16 | g << 8 | b);
    }
}
static void blend(int x, int y, int w, int h, u32 c, int a) { for (int j = 0; j < h; j++) hspan(x, y + j, w, c, a); }
static int cinset(int r, int j) {                                /* how far row j (0 = outermost) is cut off by a corner of radius r */
    if (j >= r) return 0;
    int dy2 = 2 * (r - j) - 1, i = 0;
    while (i < r && (2 * (r - i) - 1) * (2 * (r - i) - 1) + dy2 * dy2 > 4 * r * r) i++;
    return i;
}
static void rfill(int x, int y, int w, int h, int r, int rt, int rb, u32 c1, u32 c2, int a) {
    for (int j = 0; j < h; j++) {
        int in = 0;
        if (rt && j < r) in = cinset(r, j); else if (rb && h - 1 - j < r) in = cinset(r, h - 1 - j);
        hspan(x + in, y + j, w - 2 * in, lerp(c1, c2, j, h - 1), a);
    }
}
static void rbox(int x, int y, int w, int h, int r, u32 border, u32 c1, u32 c2) {
    rfill(x, y, w, h, r, 1, 1, border, border, 255);
    rfill(x + 1, y + 1, w - 2, h - 2, r > 0 ? r - 1 : 0, 1, 1, c1, c2, 255);
}
static void disc(int cx, int cy, int r, u32 c1, u32 c2, int a) { rfill(cx - r, cy - r, 2 * r, 2 * r, r, 1, 1, c1, c2, a); }
static void bevel(int x, int y, int w, int h, int raised) {      /* thin flat outline */
    u32 c = raised ? 0xA4A4A4 : 0x8E8E8E;
    fill(x, y, w, 1, c); fill(x, y + h - 1, w, 1, c); fill(x, y, 1, h, c); fill(x + w - 1, y, 1, h, c);
}
static void button(int x, int y, int w, int h, const char *label, int down) {     /* Aqua push button */
    if (down) rbox(x, y, w, h, 6, 0x2A5DB0, 0x7DB2F8, 0x2F6FD6);
    else      rbox(x, y, w, h, 6, 0x8A8A8A, 0xFFFFFF, 0xCDCDCD);
    int tw = (int)strlen(label) * 8;
    text(x + (w - tw) / 2, y + (h - 16) / 2, label, down ? C_WHITE : C_BLACK);
}
static void field(int x, int y, int w, int h) { fill(x, y, w, h, C_TEXTBG); bevel(x, y, w, h, 0); }
static int mx, my;
static int inr(int px, int py, int x, int y, int w, int h) { return px >= x && px < x + w && py >= y && py < y + h; }

/* ================= time ================= */
struct finfo { unsigned long nodes_used, nodes_max, bytes_used, mem_total, mem_free, ticks; };
static unsigned long now_ms(void) {
    struct finfo f;
    if (syscall(401, (long)&f, 0, 0, 0) < 0) return 0;
    return f.ticks * 10;                                         /* 100 Hz timer */
}

/* ================= keyboard ================= */
enum { K_UP = 0x101, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END, K_DEL, K_PGUP, K_PGDN };
static int m_shift, m_ctrl, m_alt, m_caps;
static const char km_lo[58] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', 127, '\t',
    'q','w','e','r','t','y','u','i','o','p','[',']', '\n', 0,
    'a','s','d','f','g','h','j','k','l',';','\'','`', 0, '\\',
    'z','x','c','v','b','n','m',',','.','/', 0, '*', 0, ' '
};
static const char km_hi[58] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', 127, '\t',
    'Q','W','E','R','T','Y','U','I','O','P','{','}', '\n', 0,
    'A','S','D','F','G','H','J','K','L',':','"','~', 0, '|',
    'Z','X','C','V','B','N','M','<','>','?', 0, '*', 0, ' '
};
static int translate(int code, int ext) {                        /* scancode -> character / K_* (0 = none) */
    if (ext) {
        switch (code) {
        case 0x48: return K_UP;   case 0x50: return K_DOWN;
        case 0x4B: return K_LEFT; case 0x4D: return K_RIGHT;
        case 0x47: return K_HOME; case 0x4F: return K_END;
        case 0x53: return K_DEL;  case 0x49: return K_PGUP; case 0x51: return K_PGDN;
        case 0x1C: return '\n';   case 0x35: return '/';
        }
        return 0;
    }
    if (code >= 58) return 0;
    char ch = (m_shift) ? km_hi[code] : km_lo[code];
    if (m_caps && ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'))) ch ^= 0x20;
    if (m_ctrl) {
        if (ch >= 'a' && ch <= 'z') return ch - 'a' + 1;
        if (ch >= 'A' && ch <= 'Z') return ch - 'A' + 1;
        if (ch == '[') return 27;
        if (ch == '\\') return 28;
        return 0;
    }
    return (unsigned char)ch;
}

/* ================= windows ================= */
enum { K_ABOUT, K_PROCS, K_SYS, K_TERM, K_FILES, K_EDIT, K_PKG };
#define TITLE_H 22
#define MAXWIN 12
struct win { int x, y, w, h, kind, min, seq, zoom, sx, sy, sw, sh; char title[72]; void *d; };
static struct win *wins[MAXWIN];
static int nwin;
static int dirty = 1;

static void client_rect(struct win *w, int *x, int *y, int *cw, int *ch) {
    *x = w->x + 3; *y = w->y + 3 + TITLE_H; *cw = w->w - 6; *ch = w->h - 6 - TITLE_H;
}
static int active_index(void) { for (int i = nwin - 1; i >= 0; i--) if (!wins[i]->min) return i; return -1; }
static void raise_win(int i) {
    struct win *t = wins[i];
    for (int k = i; k < nwin - 1; k++) wins[k] = wins[k + 1];
    wins[nwin - 1] = t;
}

/* ---------- Terminal ---------- */
#define TC 80
#define TR 24
struct term {
    int master, pid;
    u8 ch[TR][TC], at[TR][TC];
    int cx, cy, st, np, p[8], priv;
    u8 fg, bg, bold, rev;
    u8 (*sbc)[TC], (*sba)[TC];                                       /* scrollback ring */
    int sbn, sboff;
};
#define SB 300
static u8 t_attr(struct term *t) {
    u8 f = (u8)(t->fg | (t->bold ? 8 : 0)), b = t->bg;
    if (t->rev) { u8 x = (u8)(f & 7); f = (u8)(b | (t->bold ? 8 : 0)); b = x; }
    return (u8)(b << 4 | f);
}
static void t_clear(struct term *t, int y, int a, int b) {
    for (int x = a; x < b; x++) { t->ch[y][x] = ' '; t->at[y][x] = t_attr(t); }
}
static void t_nl(struct term *t) {
    if (++t->cy >= TR) {
        if (t->sbc) {
            int k = t->sbn % SB;
            memcpy(t->sbc[k], t->ch[0], TC); memcpy(t->sba[k], t->at[0], TC);
            t->sbn++;
            int vis = t->sbn < SB ? t->sbn : SB;
            if (t->sboff && t->sboff < vis) t->sboff++;
        }
        memmove(t->ch[0], t->ch[1], (TR - 1) * TC);
        memmove(t->at[0], t->at[1], (TR - 1) * TC);
        t->cy = TR - 1;
        t_clear(t, TR - 1, 0, TC);
    }
}
static void t_put(struct term *t, u8 c) {
    if (t->cx >= TC) { t->cx = 0; t_nl(t); }
    t->ch[t->cy][t->cx] = c; t->at[t->cy][t->cx] = t_attr(t);
    t->cx++;
}
static int t_par(struct term *t, int i, int def) { return (i < t->np && t->p[i] > 0) ? t->p[i] : def; }
static void t_csi(struct term *t, u8 c) {
    if (t->priv) return;                                         /* ESC[?...h/l: ignored */
    int n = t_par(t, 0, 1);
    switch (c) {
    case 'm':
        if (t->np == 0) { t->fg = 7; t->bg = 0; t->bold = 0; t->rev = 0; }
        for (int i = 0; i < t->np; i++) {
            int v = t->p[i];
            if (v == 0) { t->fg = 7; t->bg = 0; t->bold = 0; t->rev = 0; }
            else if (v == 1) t->bold = 1;
            else if (v == 22) t->bold = 0;
            else if (v == 7) t->rev = 1;
            else if (v == 27) t->rev = 0;
            else if (v >= 30 && v <= 37) t->fg = ansi2vga[v - 30];
            else if (v == 39) t->fg = 7;
            else if (v >= 40 && v <= 47) t->bg = ansi2vga[v - 40];
            else if (v == 49) t->bg = 0;
            else if (v >= 90 && v <= 97) { t->fg = ansi2vga[v - 90]; t->bold = 1; }
        }
        break;
    case 'K': {
        int m = t->np ? t->p[0] : 0;
        if (m == 0) t_clear(t, t->cy, t->cx < TC ? t->cx : TC, TC);
        else if (m == 1) t_clear(t, t->cy, 0, (t->cx + 1 < TC) ? t->cx + 1 : TC);
        else t_clear(t, t->cy, 0, TC);
        break;
    }
    case 'J': {
        int m = t->np ? t->p[0] : 0;
        if (m == 0) { t_clear(t, t->cy, t->cx < TC ? t->cx : TC, TC); for (int y = t->cy + 1; y < TR; y++) t_clear(t, y, 0, TC); }
        else if (m == 1) { for (int y = 0; y < t->cy; y++) t_clear(t, y, 0, TC); t_clear(t, t->cy, 0, (t->cx + 1 < TC) ? t->cx + 1 : TC); }
        else for (int y = 0; y < TR; y++) t_clear(t, y, 0, TC);
        break;
    }
    case 'H': case 'f':
        t->cy = t_par(t, 0, 1) - 1; t->cx = t_par(t, 1, 1) - 1;
        if (t->cy >= TR) t->cy = TR - 1;
        if (t->cx >= TC) t->cx = TC - 1;
        break;
    case 'A': t->cy -= n; if (t->cy < 0) t->cy = 0; break;
    case 'B': t->cy += n; if (t->cy >= TR) t->cy = TR - 1; break;
    case 'C': t->cx += n; if (t->cx >= TC) t->cx = TC - 1; break;
    case 'D': t->cx -= n; if (t->cx < 0) t->cx = 0; break;
    case 'G': t->cx = n - 1; if (t->cx >= TC) t->cx = TC - 1; break;
    case 'd': t->cy = n - 1; if (t->cy >= TR) t->cy = TR - 1; break;
    case 'P': {                                                  /* delete n characters */
        int x = t->cx < TC ? t->cx : TC - 1;
        if (n > TC - x) n = TC - x;
        memmove(&t->ch[t->cy][x], &t->ch[t->cy][x + n], TC - x - n);
        memmove(&t->at[t->cy][x], &t->at[t->cy][x + n], TC - x - n);
        t_clear(t, t->cy, TC - n, TC);
        break;
    }
    case '@': {                                                  /* insert n blanks */
        int x = t->cx < TC ? t->cx : TC - 1;
        if (n > TC - x) n = TC - x;
        memmove(&t->ch[t->cy][x + n], &t->ch[t->cy][x], TC - x - n);
        memmove(&t->at[t->cy][x + n], &t->at[t->cy][x], TC - x - n);
        t_clear(t, t->cy, x, x + n);
        break;
    }
    }
}
static void t_feed(struct term *t, u8 b) {
    switch (t->st) {
    case 0:
        if (b == 27) t->st = 1;
        else if (b == '\r') t->cx = 0;
        else if (b == '\n') t_nl(t);
        else if (b == '\b') { if (t->cx > 0) t->cx--; }
        else if (b == '\t') { t->cx = (t->cx + 8) & ~7; if (t->cx >= TC) t->cx = TC - 1; }
        else if (b >= 32 && b < 127) t_put(t, b);
        else if (b >= 0xC0) t_put(t, '?');                       /* non-ASCII: the font has no glyph */
        break;
    case 1:
        if (b == '[') { t->st = 2; t->np = 0; t->priv = 0; memset(t->p, 0, sizeof t->p); }
        else if (b == ']') t->st = 3;
        else t->st = 0;
        break;
    case 2:
        if (b == '?') t->priv = 1;
        else if (b >= '0' && b <= '9') { if (t->np == 0) t->np = 1; t->p[t->np - 1] = t->p[t->np - 1] * 10 + (b - '0'); }
        else if (b == ';') { if (t->np == 0) t->np = 1; if (t->np < 8) t->np++; }
        else { t_csi(t, b); t->st = 0; }
        break;
    case 3: if (b == 7) t->st = 0; else if (b == 27) t->st = 4; break;
    default: t->st = 0; break;
    }
}

static int term_start(struct term *t) {
    char path[32];
    int m = -1, idx = -1;
    for (int i = 0; i < 4; i++) {
        snprintf(path, sizeof path, "/dev/ptmx%d", i);
        int fd = open(path, O_RDWR | 04000);
        if (fd < 0) continue;
        if (syscall(16, fd, PTY_CLAIM, 0, 0) < 0) { close(fd); continue; }
        m = fd; idx = i; break;
    }
    if (m < 0) return -1;
    syscall(72, m, 2, 1, 0);                                     /* close-on-exec */
    struct { u16 r, c, x, y; } ws = { TR, TC, 0, 0 };
    syscall(16, m, TIOCSWINSZ, (long)&ws, 0);
    t->master = m;
    t->fg = 7; t->bg = 0;
    for (int y = 0; y < TR; y++) t_clear(t, y, 0, TC);
    pid_t pid = fork();
    if (pid < 0) { syscall(16, m, PTY_RELEASE, 0, 0); close(m); return -1; }
    if (pid == 0) {
        setpgid(0, 0);
        snprintf(path, sizeof path, "/dev/pts%d", idx);
        int s = open(path, O_RDWR);
        if (s < 0) _exit(126);
        int pg = getpid();
        syscall(16, s, TIOCSPGRP, (long)&pg, 0);
        dup2(s, 0); dup2(s, 1); dup2(s, 2);
        if (s > 2) close(s);
        signal(SIGINT, SIG_DFL); signal(SIGQUIT, SIG_DFL);
        chdir("/home/user");
        char *a[] = { "/bin/nsh", 0 };
        execv(a[0], a);
        _exit(127);
    }
    t->pid = pid;
    return 0;
}
static void term_stop(struct term *t) {
    if (t->pid > 0) {
        kill(-t->pid, SIGKILL);
        kill(t->pid, SIGKILL);
        waitpid(t->pid, NULL, 0);
    }
    syscall(16, t->master, PTY_RELEASE, 0, 0);
    close(t->master);
    free(t->sbc); free(t->sba);
}
static void term_send(struct term *t, int ch) {
    char b[8]; int n = 0;
    if (ch < 0x100) { b[n++] = (char)(ch == '\n' ? '\r' : ch); }
    else {
        const char *s = 0;
        switch (ch) {
        case K_UP: s = "\033[A"; break;   case K_DOWN: s = "\033[B"; break;
        case K_RIGHT: s = "\033[C"; break; case K_LEFT: s = "\033[D"; break;
        case K_HOME: s = "\033[H"; break; case K_END: s = "\033[F"; break;
        case K_DEL: s = "\033[3~"; break; case K_PGUP: s = "\033[5~"; break; case K_PGDN: s = "\033[6~"; break;
        }
        if (!s) return;
        n = (int)strlen(s); memcpy(b, s, (size_t)n);
    }
    write(t->master, b, (size_t)n);
}

/* ---------- Notepad ---------- */
#define EDIT_MAX 65536
struct edit { char *buf; int len, pos, top; char path[160]; char status[48]; int mod; };
static int line_start(struct edit *e, int p) { while (p > 0 && e->buf[p - 1] != '\n') p--; return p; }
static int line_end(struct edit *e, int p) { while (p < e->len && e->buf[p] != '\n') p++; return p; }
static void edit_insert(struct edit *e, const char *s, int n) {
    if (e->len + n >= EDIT_MAX) return;
    memmove(e->buf + e->pos + n, e->buf + e->pos, (size_t)(e->len - e->pos));
    memcpy(e->buf + e->pos, s, (size_t)n);
    e->pos += n; e->len += n; e->mod = 1;
}
static void edit_save(struct edit *e) {
    int fd = open(e->path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { snprintf(e->status, sizeof e->status, "Cannot save %s", e->path); return; }
    write(fd, e->buf, (size_t)e->len);
    close(fd);
    e->mod = 0;
    snprintf(e->status, sizeof e->status, "Saved");
}
static void edit_key(struct edit *e, int ch) {
    e->status[0] = 0;
    if (ch == 19) { edit_save(e); return; }                      /* Ctrl+S */
    if (ch == '\n' || ch == '\r') edit_insert(e, "\n", 1);
    else if (ch == '\t') edit_insert(e, "    ", 4);
    else if (ch >= 32 && ch < 127) { char c = (char)ch; edit_insert(e, &c, 1); }
    else if (ch == 127 || ch == 8) { if (e->pos > 0) { memmove(e->buf + e->pos - 1, e->buf + e->pos, (size_t)(e->len - e->pos)); e->pos--; e->len--; e->mod = 1; } }
    else if (ch == K_DEL) { if (e->pos < e->len) { memmove(e->buf + e->pos, e->buf + e->pos + 1, (size_t)(e->len - e->pos - 1)); e->len--; e->mod = 1; } }
    else if (ch == K_LEFT) { if (e->pos > 0) e->pos--; }
    else if (ch == K_RIGHT) { if (e->pos < e->len) e->pos++; }
    else if (ch == K_HOME) e->pos = line_start(e, e->pos);
    else if (ch == K_END) e->pos = line_end(e, e->pos);
    else if (ch == K_UP || ch == K_PGUP || ch == K_DOWN || ch == K_PGDN) {
        int steps = (ch == K_PGUP || ch == K_PGDN) ? 15 : 1;
        int col = e->pos - line_start(e, e->pos);
        for (int s = 0; s < steps; s++) {
            int ls = line_start(e, e->pos);
            if (ch == K_UP || ch == K_PGUP) {
                if (ls == 0) break;
                int pl = line_start(e, ls - 1);
                e->pos = pl + ((ls - 1 - pl) < col ? (ls - 1 - pl) : col);
            } else {
                int le = line_end(e, e->pos);
                if (le >= e->len) break;
                int nl = le + 1, ne = line_end(e, nl);
                e->pos = nl + ((ne - nl) < col ? (ne - nl) : col);
            }
        }
    }
}
static void win_title(struct win *w, const char *a, const char *b, int mod) {
    snprintf(w->title, sizeof w->title, "%s%s%s", a, b, mod ? " *" : "");
}

/* ---------- Files ---------- */
struct fent { char name[60]; int dir; long size; };
struct files { char path[192]; struct fent e[256]; int n, sel, top; unsigned long lastclick; int lastidx; };
static void files_load(struct files *f) {
    f->n = 0; f->sel = 0; f->top = 0;
    DIR *d = opendir(f->path);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) && f->n < 256) {
        if (!strcmp(de->d_name, ".")) continue;
        if (!strcmp(de->d_name, "..") && !strcmp(f->path, "/")) continue;
        struct fent *e = &f->e[f->n++];
        strncpy(e->name, de->d_name, sizeof e->name - 1); e->name[sizeof e->name - 1] = 0;
        e->dir = de->d_type == DT_DIR;
        char full[300];
        snprintf(full, sizeof full, "%s/%s", strcmp(f->path, "/") ? f->path : "", de->d_name);
        struct stat st;
        e->size = 0;
        if (stat(full, &st) == 0) { e->size = st.st_size; if (S_ISDIR(st.st_mode)) e->dir = 1; }
    }
    closedir(d);
    for (int i = 1; i < f->n; i++) {                             /* ".." first, folders, then names */
        struct fent t = f->e[i];
        int j = i - 1;
        for (; j >= 0; j--) {
            struct fent *o = &f->e[j];
            int less;
            if (!strcmp(t.name, "..")) less = strcmp(o->name, "..") != 0;
            else if (!strcmp(o->name, "..")) less = 0;
            else if (t.dir != o->dir) less = t.dir > o->dir;
            else less = strcmp(t.name, o->name) < 0;
            if (!less) break;
            f->e[j + 1] = *o;
        }
        f->e[j + 1] = t;
    }
}

/* ---------- Processes ---------- */
struct pinfo { int pid, ppid, pgid, state; char name[24]; };
struct procs { struct pinfo p[64]; int n, sel; };
static void procs_refresh(struct procs *s) {
    int keep = s->sel >= 0 && s->sel < s->n ? s->p[s->sel].pid : -1;
    s->n = 0;
    struct pinfo p;
    for (long i = 0; i < 64; i++)
        if (syscall(400, i, (long)&p, 0, 0) == 1) s->p[s->n++] = p;
    s->sel = -1;
    for (int i = 0; i < s->n; i++) if (s->p[i].pid == keep) s->sel = i;
}

/* ---------- Software (package installer) ---------- */
struct pkgitem { char path[160], name[48], ver[24], desc[160], run[48]; int inst; long size; };
struct pkgs { struct pkgitem it[48]; int n, sel, top; char status[200]; };
static const char *pkg_dirs[] = { "/usr/share/packages", "/home/user", "/tmp", 0 };
static void pkg_refresh(struct pkgs *s) {
    char keep[48] = "";
    if (s->sel >= 0 && s->sel < s->n) snprintf(keep, sizeof keep, "%s", s->it[s->sel].name);
    s->n = 0; s->sel = -1;
    for (int d = 0; pkg_dirs[d]; d++) {
        DIR *dir = opendir(pkg_dirs[d]);
        if (!dir) continue;
        struct dirent *e;
        while ((e = readdir(dir)) && s->n < 48) {
            size_t n = strlen(e->d_name);
            if (n < 5 || strcmp(e->d_name + n - 4, ".npk")) continue;
            struct pkgitem *it = &s->it[s->n];
            struct npkhdr h;
            snprintf(it->path, sizeof it->path, "%s/%s", pkg_dirs[d], e->d_name);
            if (npk_header(it->path, &h) < 0) continue;
            snprintf(it->name, sizeof it->name, "%s", h.name); snprintf(it->ver, sizeof it->ver, "%s", h.version);
            snprintf(it->desc, sizeof it->desc, "%s", h.desc); snprintf(it->run, sizeof it->run, "%s", h.run);
            it->size = h.size; it->inst = npk_installed(h.name);
            s->n++;
        }
        closedir(dir);
    }
    for (int i = 1; i < s->n; i++) {
        struct pkgitem t = s->it[i]; int j = i - 1;
        while (j >= 0 && strcmp(s->it[j].name, t.name) > 0) { s->it[j + 1] = s->it[j]; j--; }
        s->it[j + 1] = t;
    }
    for (int i = 0; i < s->n; i++) if (!strcmp(s->it[i].name, keep)) s->sel = i;
    if (s->sel < 0 && s->n) s->sel = 0;
}
static int run_capture(char *const argv[], char *out, size_t n) {
    int pf[2];
    out[0] = 0;
    if (pipe(pf) < 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(pf[0]); close(pf[1]); return -1; }
    if (pid == 0) {
        dup2(pf[1], 1); dup2(pf[1], 2); close(pf[0]); close(pf[1]);
        signal(SIGINT, SIG_DFL);
        execv(argv[0], argv);
        _exit(127);
    }
    close(pf[1]);
    size_t got = 0; ssize_t r;
    while (got < n - 1 && (r = read(pf[0], out + got, n - 1 - got)) > 0) got += (size_t)r;
    out[got] = 0;
    close(pf[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    while (got && (out[got - 1] == '\n' || out[got - 1] == ' ')) out[--got] = 0;
    char *nl = strrchr(out, '\n');                           /* keep only the last line */
    if (nl) memmove(out, nl + 1, strlen(nl));
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* ---------- create / destroy ---------- */
static struct win *win_new(int kind, int w, int h, const char *title) {
    if (nwin >= MAXWIN) return NULL;
    struct win *n = calloc(1, sizeof *n);
    if (!n) return NULL;
    static int cascade;
    static int seqno;
    n->kind = kind; n->w = w; n->h = h; n->seq = ++seqno;
    n->x = 50 + (cascade % 8) * 28; n->y = 44 + (cascade % 8) * 26; cascade++;
    if (n->x + w > W) n->x = W - w;
    if (n->x < 0) n->x = 0;
    if (n->y + h > H - 80) n->y = H - 80 - h;
    if (n->y < 30) n->y = 30;
    snprintf(n->title, sizeof n->title, "%s", title);
    wins[nwin++] = n;
    return n;
}
static struct win *find_kind(int kind) { for (int i = 0; i < nwin; i++) if (wins[i]->kind == kind) return wins[i]; return NULL; }
static void show_win(struct win *w) {
    w->min = 0;
    for (int i = 0; i < nwin; i++) if (wins[i] == w) { raise_win(i); break; }
}
static void close_win(int i) {
    struct win *w = wins[i];
    if (w->kind == K_TERM) term_stop(w->d);
    if (w->kind == K_EDIT) free(((struct edit *)w->d)->buf);
    free(w->d); free(w);
    for (int k = i; k < nwin - 1; k++) wins[k] = wins[k + 1];
    nwin--;
}
static void open_edit(const char *path) {
    struct win *w = win_new(K_EDIT, 560, 420, "Notepad");
    if (!w) return;
    struct edit *e = calloc(1, sizeof *e);
    e->buf = malloc(EDIT_MAX);
    if (!e->buf) { free(e); free(w); nwin--; return; }
    w->d = e;
    snprintf(e->path, sizeof e->path, "%s", path ? path : "/home/user/untitled.txt");
    if (path) {
        int fd = open(path, O_RDONLY);
        if (fd >= 0) {
            ssize_t n = read(fd, e->buf, EDIT_MAX - 1);
            if (n > 0) e->len = (int)n;
            close(fd);
        }
    }
    const char *base = strrchr(e->path, '/');
    win_title(w, "Notepad - ", base ? base + 1 : e->path, 0);
}
static void open_files(const char *path) {
    struct win *w = win_new(K_FILES, 480, 360, "Files");
    if (!w) return;
    struct files *f = calloc(1, sizeof *f);
    if (!f) { nwin--; free(w); return; }
    w->d = f;
    snprintf(f->path, sizeof f->path, "%s", path ? path : "/home/user");
    files_load(f); f->lastidx = -1;
    dirty = 1;
}
static void open_app(int kind) {
    struct win *w = NULL;
    if (kind == K_ABOUT || kind == K_PROCS || kind == K_SYS || kind == K_PKG) {
        w = find_kind(kind);
        if (w) { show_win(w); dirty = 1; return; }
    }
    switch (kind) {
    case K_ABOUT: w = win_new(K_ABOUT, 360, 230, "About Neutron"); break;
    case K_SYS:   w = win_new(K_SYS, 420, 250, "System"); break;
    case K_PROCS: w = win_new(K_PROCS, 440, 340, "Processes");
        if (w) { w->d = calloc(1, sizeof(struct procs)); if (!w->d) { nwin--; free(w); return; } procs_refresh(w->d); }
        break;
    case K_PKG: w = win_new(K_PKG, 620, 440, "Software");
        if (w) {
            struct pkgs *ps = calloc(1, sizeof *ps);
            if (!ps) { nwin--; free(w); return; }
            w->d = ps; ps->sel = -1; pkg_refresh(ps);
            snprintf(ps->status, sizeof ps->status, "%d package%s available. Packages are installed from local .npk files.", ps->n, ps->n == 1 ? "" : "s");
        }
        break;
    case K_FILES: open_files(NULL); return;
    case K_TERM: w = win_new(K_TERM, TC * 8 + 6, TR * 16 + 6 + TITLE_H, "Terminal");
        if (w) {
            struct term *t = calloc(1, sizeof *t);
            w->d = t;
            if (!t) { free(w); nwin--; return; }
            t->sbc = calloc(SB, TC); t->sba = calloc(SB, TC);
            if (!t->sbc || !t->sba) { free(t->sbc); free(t->sba); t->sbc = t->sba = 0; }
            if (term_start(t) < 0) { free(t->sbc); free(t->sba); free(t); free(w); nwin--; return; }
        }
        break;
    case K_EDIT: open_edit(NULL); return;
    }
    dirty = 1;
}

/* ================= app drawing ================= */
static void draw_text_lines(int ox, int oy, const char *const *l, int n) { for (int i = 0; i < n; i++) text(ox, oy + i * 20, l[i], C_BLACK); }

static void draw_about(int ox, int oy, int cw, int ch) {
    (void)ch;
    rbox(ox + 14, oy + 14, 56, 56, 13, 0x1F4FA8, 0x7DB6FF, 0x2C6FE0);
    rfill(ox + 17, oy + 17, 50, 22, 10, 1, 0, 0xFFFFFF, 0xFFFFFF, 70);
    text(ox + 38, oy + 34, "N", C_WHITE);
    text(ox + 84, oy + 14, "Neutron", C_BLACK); text(ox + 85, oy + 14, "Neutron", C_BLACK);
    text(ox + 84, oy + 34, "Desktop Environment", C_BLACK);
    text(ox + 84, oy + 54, "Window Manager " NWM_VERSION, 0x555555);
    fill(ox + 10, oy + 82, cw - 20, 1, 0xC0C0C0);
    const char *l[] = { "Runs on protokernel.", "Terminal, Files, Notepad, Processes", "and System are built into nwm.", "", "Ctrl+Alt+Backspace: exit to console" };
    draw_text_lines(ox + 14, oy + 94, l, 5);
}
static void draw_sys(int ox, int oy, int cw, int ch) {
    (void)ch;
    char u[6][65]; char line[96];
    memset(u, 0, sizeof u);
    syscall(63, (long)u, 0, 0, 0);
    unsigned char si[112]; memset(si, 0, sizeof si);
    syscall(99, (long)si, 0, 0, 0);
    struct finfo f; memset(&f, 0, sizeof f);
    syscall(401, (long)&f, 0, 0, 0);
    long up = *(long *)si;
    int y = oy + 12;
    field(ox + 8, oy + 6, cw - 16, 190);
    snprintf(line, sizeof line, "Kernel      %s %s", u[0], u[2]); text(ox + 16, y, line, C_BLACK); y += 20;
    snprintf(line, sizeof line, "Machine     %s", u[4]); text(ox + 16, y, line, C_BLACK); y += 20;
    snprintf(line, sizeof line, "Memory      %lu / %lu KB used", (f.mem_total - f.mem_free) >> 10, f.mem_total >> 10); text(ox + 16, y, line, C_BLACK); y += 20;
    snprintf(line, sizeof line, "Uptime      %ld:%02ld:%02ld", up / 3600, up / 60 % 60, up % 60); text(ox + 16, y, line, C_BLACK); y += 20;
    snprintf(line, sizeof line, "Processes   %d", *(unsigned short *)(si + 80)); text(ox + 16, y, line, C_BLACK); y += 20;
    snprintf(line, sizeof line, "Screen      %dx%d", W, H); text(ox + 16, y, line, C_BLACK); y += 20;
    snprintf(line, sizeof line, "Files       %lu nodes (%lu KB)", f.nodes_used, f.bytes_used >> 10); text(ox + 16, y, line, C_BLACK); y += 20;
    snprintf(line, sizeof line, "nwm         " NWM_VERSION); text(ox + 16, y, line, C_BLACK);
}
static void draw_procs(int ox, int oy, int cw, int ch, struct procs *s) {
    int lh = 16, listh = ch - 46;
    field(ox + 6, oy + 6, cw - 12, listh);
    set_clip(ox + 8, oy + 8, cw - 16, listh - 4);
    text(ox + 12, oy + 8, "  PID  PPID  S  NAME", C_DARK);
    static const char *st = "?RSZ";
    for (int i = 0; i < s->n && 20 + (i + 1) * lh < listh; i++) {
        int y = oy + 8 + (i + 1) * lh;
        if (i == s->sel) fill(ox + 8, y, cw - 16, lh, C_NAVY);
        char line[64];
        snprintf(line, sizeof line, "%5d %5d  %c  %s", s->p[i].pid, s->p[i].ppid, st[s->p[i].state & 3], s->p[i].name);
        text(ox + 12, y, line, i == s->sel ? C_WHITE : C_BLACK);
    }
    set_clip(ox, oy, cw, ch);
    button(ox + cw - 120, oy + ch - 34, 112, 26, "End Process", 0);
}
static void draw_term(int ox, int oy, struct term *t, int focus) {
    int off = t->sboff;
    for (int y = 0; y < TR; y++) {
        const u8 *rc, *ra;
        int v = y - off;
        if (v >= 0) { rc = t->ch[v]; ra = t->at[v]; }
        else { int idx = (t->sbn + v) % SB; rc = t->sbc[idx]; ra = t->sba[idx]; }
        for (int x = 0; x < TC; x++) {
            u8 at = ra[x];
            if (focus && !off && y == t->cy && x == (t->cx < TC ? t->cx : TC - 1)) at = (u8)((at << 4) | (at >> 4));
            u32 bg = vga_pal[at >> 4];
            fill(ox + x * 8, oy + y * 16, 8, 16, bg);
            if (rc[x] != ' ') glyph(ox + x * 8, oy + y * 16, rc[x], vga_pal[at & 15]);
        }
    }
    if (off) { fill(ox + TC * 8 - 150, oy, 150, 16, C_NAVY); text(ox + TC * 8 - 146, oy, "scrollback (Shift+PgDn)", C_WHITE); }
}
#define ROWH 20
static void mini(int kind, int x, int y) {                       /* 16x16 icons: 0 file, 1 folder, 2 package */
    if (kind == 1) { rfill(x, y + 2, 7, 4, 2, 1, 0, 0x3C84D0, 0x5CA2EC, 255); rbox(x, y + 4, 16, 11, 3, 0x2F6FB8, 0x8CCBFF, 0x4A9AF0); }
    else if (kind == 2) { rbox(x + 1, y + 3, 14, 12, 2, 0x8A5A2B, 0xE6B26B, 0xC48A44); fill(x + 7, y + 3, 2, 12, 0x3B7BE0); }
    else {
        rbox(x + 3, y, 11, 15, 2, 0x8A8A8A, 0xFFFFFF, 0xE4E4E4);
        for (int k = 0; k < 3; k++) fill(x + 5, y + 4 + k * 3, 7, 1, 0x9AA0B0);
    }
}
static void fmt_size(char *o, size_t n, long sz) {
    if (sz < 1024) snprintf(o, n, "%ld B", sz); else if (sz < 1024 * 1024) snprintf(o, n, "%ld KB", sz / 1024);
    else snprintf(o, n, "%ld.%ld MB", sz >> 20, (sz >> 20 ? (sz * 10 >> 20) % 10 : 0));
}
static void scrollbar(int x, int y, int h, int total, int rows, int top) {
    fill(x, y, 14, h, 0xF0F0F0); fill(x, y, 1, h, 0xC8C8C8);
    int th = h * rows / (total ? total : 1); if (th < 22) th = 22; if (th > h) th = h;
    int free_ = h - th, py = total > rows ? free_ * top / (total - rows) : 0;
    rbox(x + 2, y + py, 11, th, 5, 0x7A7A7A, 0xD8D8D8, 0xA8A8A8);
}
static void draw_files(int ox, int oy, int cw, int ch, struct files *f) {
    button(ox + 6, oy + 6, 40, 24, "Up", 0);
    button(ox + 50, oy + 6, 56, 24, "Home", 0);
    field(ox + 112, oy + 6, cw - 118, 24);
    set_clip(ox + 114, oy + 8, cw - 122, 20);
    text(ox + 118, oy + 10, f->path, C_BLACK);
    set_clip(ox, oy, cw, ch);
    int ly = oy + 36, lh = ch - 42, rows = (lh - 4) / ROWH;
    field(ox + 6, ly, cw - 12, lh);
    set_clip(ox + 8, ly + 2, cw - 16, lh - 4);
    int sbar = f->n > rows;
    for (int i = 0; i < rows && f->top + i < f->n; i++) {
        struct fent *e = &f->e[f->top + i];
        int y = ly + 2 + i * ROWH, sel = f->top + i == f->sel;
        if (sel) fill(ox + 8, y, cw - 16 - (sbar ? 14 : 0), ROWH, C_NAVY);
        u32 c = sel ? C_WHITE : C_BLACK;
        mini(e->dir ? 1 : (strlen(e->name) > 4 && !strcmp(e->name + strlen(e->name) - 4, ".npk")) ? 2 : 0, ox + 12, y + 2);
        text(ox + 34, y + 2, e->name, c);
        char sz[24];
        if (e->dir) snprintf(sz, sizeof sz, "--"); else fmt_size(sz, sizeof sz, e->size);
        text(ox + cw - 24 - (sbar ? 14 : 0) - (int)strlen(sz) * 8, y + 2, sz, sel ? C_WHITE : 0x606060);
    }
    if (sbar) scrollbar(ox + cw - 6 - 15, ly + 2, lh - 4, f->n, rows, f->top);
    set_clip(ox, oy, cw, ch);
}
static void button2(int x, int y, int w, int h, const char *label, int on) {
    if (on) { button(x, y, w, h, label, 0); return; }
    rbox(x, y, w, h, 6, 0xB8B8B8, 0xF4F4F4, 0xE2E2E2);
    text(x + (w - (int)strlen(label) * 8) / 2, y + (h - 16) / 2, label, 0xA0A0A0);
}
static void draw_pkg(int ox, int oy, int cw, int ch, struct pkgs *s) {
    int ly = oy + 6, lh = ch - 140, rows = (lh - 24) / ROWH;
    field(ox + 6, ly, cw - 12, lh);
    fill(ox + 7, ly + 1, cw - 14, 20, 0xE4E4E4); fill(ox + 7, ly + 21, cw - 14, 1, 0xC0C0C0);
    set_clip(ox + 8, ly + 2, cw - 16, lh - 4);
    text(ox + 34, ly + 3, "Package", 0x505050); text(ox + 214, ly + 3, "Version", 0x505050); text(ox + 290, ly + 3, "Status", 0x505050);
    int sbar = s->n > rows;
    for (int i = 0; i < rows && s->top + i < s->n; i++) {
        struct pkgitem *it = &s->it[s->top + i];
        int y = ly + 24 + i * ROWH, sel = s->top + i == s->sel;
        if (sel) fill(ox + 8, y, cw - 16 - (sbar ? 14 : 0), ROWH, C_NAVY);
        mini(2, ox + 12, y + 2);
        text(ox + 34, y + 2, it->name, sel ? C_WHITE : C_BLACK);
        text(ox + 214, y + 2, it->ver, sel ? C_WHITE : 0x606060);
        text(ox + 290, y + 2, it->inst ? "Installed" : "Not installed", sel ? C_WHITE : (it->inst ? 0x1F8A3A : 0x808080));
    }
    if (!s->n) text(ox + 20, ly + 40, "No packages found in /usr/share/packages, /home/user or /tmp.", 0x606060);
    if (sbar) scrollbar(ox + cw - 6 - 15, ly + 23, lh - 25, s->n, rows, s->top);
    set_clip(ox, oy, cw, ch);
    int dy = ly + lh + 8;
    struct pkgitem *it = s->sel >= 0 && s->sel < s->n ? &s->it[s->sel] : 0;
    if (it) {
        char l[220]; char sz[24];
        fmt_size(sz, sizeof sz, it->size);
        snprintf(l, sizeof l, "%s %s", it->name, it->ver);
        text(ox + 12, dy, l, C_BLACK); text(ox + 13, dy, l, C_BLACK);
        set_clip(ox + 8, dy + 20, cw - 16, 60);
        text(ox + 12, dy + 20, it->desc, 0x303030);
        snprintf(l, sizeof l, "Package file: %s (%s)", it->path, sz);
        text(ox + 12, dy + 38, l, 0x707070);
        if (it->run[0]) { snprintf(l, sizeof l, "Start with: %s", it->run); text(ox + 12, dy + 56, l, 0x707070); }
        set_clip(ox, oy, cw, ch);
    }
    int by = ch - 34;
    button2(ox + 8, oy + by, 104, 26, it && it->inst ? "Reinstall" : "Install", it != 0);
    button2(ox + 118, oy + by, 90, 26, "Remove", it && it->inst);
    button2(ox + 214, oy + by, 90, 26, "Open", it && it->inst && it->run[0]);
    button(ox + cw - 98, oy + by, 90, 26, "Refresh", 0);
    set_clip(ox + 312, oy + by, cw - 312 - 104, 26);
    text(ox + 314, oy + by + 5, s->status, 0x404040);
    set_clip(ox, oy, cw, ch);
}
static void pkg_click(struct win *w, int lx, int ly, int cw, int ch) {
    struct pkgs *s = w->d;
    int lh = ch - 140, rows = (lh - 24) / ROWH, by = ch - 34;
    struct pkgitem *it = s->sel >= 0 && s->sel < s->n ? &s->it[s->sel] : 0;
    if (ly >= by && ly < by + 26) {
        char out[256];
        if (inr(lx, ly, 8, by, 104, 26) && it) {
            char *a[] = { "/bin/npk", "install", it->path, 0 };
            int rc = run_capture(a, out, sizeof out);
            snprintf(s->status, sizeof s->status, "%s%s", rc ? "Failed: " : "", out[0] ? out : "done");
            pkg_refresh(s);
        } else if (inr(lx, ly, 118, by, 90, 26) && it && it->inst) {
            char *a[] = { "/bin/npk", "remove", it->name, 0 };
            int rc = run_capture(a, out, sizeof out);
            snprintf(s->status, sizeof s->status, "%s%s", rc ? "Failed: " : "", out[0] ? out : "done");
            pkg_refresh(s);
        } else if (inr(lx, ly, 214, by, 90, 26) && it && it->inst && it->run[0]) {
            open_app(K_TERM);
            struct win *t = nwin ? wins[nwin - 1] : 0;
            if (t && t->kind == K_TERM) { for (const char *c = it->run; *c; c++) term_send(t->d, *c); term_send(t->d, '\n'); }
        } else if (inr(lx, ly, cw - 98, by, 90, 26)) {
            pkg_refresh(s);
            snprintf(s->status, sizeof s->status, "%d package%s found.", s->n, s->n == 1 ? "" : "s");
        }
        return;
    }
    if (s->n > rows && lx >= cw - 21 && ly >= 29 && ly < 6 + lh) {
        s->top += ly < 29 + (lh - 25) * s->top / (s->n - rows ? s->n - rows : 1) ? -rows : rows;
        if (s->top > s->n - rows) s->top = s->n - rows;
        if (s->top < 0) s->top = 0;
    } else if (ly >= 30 && ly < 6 + lh) {
        int i = s->top + (ly - 30) / ROWH;
        if (i < s->n && (ly - 30) / ROWH < rows) s->sel = i;
    }
}
static void draw_edit(int ox, int oy, int cw, int ch, struct edit *e, int focus) {
    int rows = (ch - 22) / 16, cols = (cw - 10) / 8;
    field(ox + 2, oy + 2, cw - 4, ch - 24);
    set_clip(ox + 4, oy + 4, cw - 8, ch - 28);
    /* keep the cursor visible */
    if (e->pos < e->top) e->top = line_start(e, e->pos);
    for (;;) {
        int n = 0;
        for (int p = line_start(e, e->pos); p > e->top; p = line_start(e, p - 1)) n++;
        if (n < rows) break;
        e->top = line_end(e, e->top) + 1;
    }
    int cpos_col = e->pos - line_start(e, e->pos), hs = cpos_col >= cols ? cpos_col - cols + 1 : 0;
    int p = e->top;
    for (int r = 0; r < rows; r++) {
        int le = line_end(e, p), ls = p;
        for (int i = ls + hs; i < le && i - ls - hs < cols; i++) {
            unsigned char c = (unsigned char)e->buf[i];
            glyph(ox + 6 + (i - ls - hs) * 8, oy + 5 + r * 16, c >= 32 && c < 127 ? c : '.', C_BLACK);
        }
        if (focus && e->pos >= ls && e->pos <= le && line_start(e, e->pos) == ls) {
            int cx = ox + 6 + (e->pos - ls - hs) * 8, cy = oy + 5 + r * 16;
            fill(cx, cy, 8, 16, C_NAVY);
            if (e->pos < le) { unsigned char c = (unsigned char)e->buf[e->pos]; glyph(cx, cy, c >= 32 && c < 127 ? c : '.', C_WHITE); }
        }
        if (le >= e->len) break;
        p = le + 1;
    }
    set_clip(ox, oy, cw, ch);
    char st[96];
    int ln = 1;
    for (int i = 0; i < e->pos; i++) if (e->buf[i] == '\n') ln++;
    snprintf(st, sizeof st, "Ln %d, Col %d  %s%s   Ctrl+S saves", ln, cpos_col + 1, e->mod ? "[modified] " : "", e->status);
    text(ox + 4, oy + ch - 18, st, C_BLACK);
}

/* ================= desktop: wallpaper, desktop icons, menu bar, dock ================= */
#define MENU_H 24
#define DOCK_CELL 58
#define DOCK_H 64
#define NDOCK 6
#define MAXDI 24
enum { A_TERM, A_FILES, A_EDIT, A_PROCS, A_SYS, A_ABOUT, A_EXIT, A_SHUTDOWN, A_SEP, A_CLOSE, A_MIN, A_ZOOM, A_WIN, A_PKG, A_WALL, A_ICONS, A_FORCE, A_RESTART };
enum { I_TERM, I_FILES, I_EDIT, I_PROCS, I_SYS, I_DISK, I_HOME, I_FOLDER, I_DOC, I_PKG };
static const struct { int icon, kind; const char *name; } dock_apps[NDOCK] = {
    { I_FILES, K_FILES, "Files" }, { I_TERM, K_TERM, "Terminal" }, { I_EDIT, K_EDIT, "Notepad" },
    { I_PROCS, K_PROCS, "Processes" }, { I_SYS, K_SYS, "System" }, { I_PKG, K_PKG, "Software" } };

static u32 *wall;
static int wall_style, show_icons = 1;
static const struct { const char *name; u32 top, bot, glow; } walls[4] = {
    { "Aqua", 0x1B4AB5, 0xA6D2FB, 0xFFFFFF }, { "Graphite", 0x1E2228, 0x9AA5B4, 0xFFFFFF },
    { "Sunset", 0x3A2A78, 0xF6A15A, 0xFFE2B0 }, { "Forest", 0x0E3B2C, 0x8ED39C, 0xE8FFE0 } };
static void make_wall(void) {
    set_clip(0, 0, W, H);
    for (int y = 0; y < H; y++) fill(0, y, W, 1, lerp(walls[wall_style].top, walls[wall_style].bot, y, H - 1));
    u32 g = walls[wall_style].glow;
    disc(W * 3 / 10, H * 14 / 10, H * 9 / 10, g, g, 22);
    disc(W * 7 / 10, H * 13 / 10, H * 8 / 10, g, g, 18);
    disc(W * 9 / 10, -H / 6, H * 5 / 10, g, g, 14);
    memcpy(wall, scene, (size_t)W * H * 4);
}
#define CFG_PATH "/home/user/.nwmrc"
static void cfg_load(void) {
    FILE *f = fopen(CFG_PATH, "r");
    if (!f) return;
    char l[64];
    while (fgets(l, sizeof l, f)) {
        if (!strncmp(l, "wall=", 5)) { int v = atoi(l + 5); if (v >= 0 && v < 4) wall_style = v; }
        else if (!strncmp(l, "icons=", 6)) show_icons = atoi(l + 6) != 0;
    }
    fclose(f);
}
static void cfg_save(void) {
    FILE *f = fopen(CFG_PATH, "w");
    if (!f) return;
    fprintf(f, "wall=%d\nicons=%d\n", wall_style, show_icons);
    fclose(f);
}

/* ---- icons, 48x48 ---- */
static void icon(int kind, int x, int y) {
    switch (kind) {
    case I_TERM:
        rbox(x + 2, y + 2, 44, 44, 9, 0x101010, 0x4C4C4C, 0x161616);
        rfill(x + 4, y + 4, 40, 16, 7, 1, 0, 0xFFFFFF, 0xFFFFFF, 38);
        text(x + 14, y + 16, ">_", 0x7CFC00);
        break;
    case I_FILES:
        rbox(x + 2, y + 2, 44, 44, 9, 0x1F4FA8, 0x7DB6FF, 0x2C6FE0);
        rfill(x + 24, y + 3, 21, 42, 8, 1, 1, 0xE8F2FF, 0xBBD6F8, 255);
        fill(x + 14, y + 15, 3, 10, 0x14224F); fill(x + 33, y + 15, 3, 10, 0x14224F);
        fill(x + 22, y + 18, 2, 10, 0x14224F);
        fill(x + 13, y + 34, 24, 2, 0x14224F); fill(x + 11, y + 32, 3, 2, 0x14224F); fill(x + 36, y + 32, 3, 2, 0x14224F);
        break;
    case I_EDIT:
        rbox(x + 9, y + 3, 30, 42, 3, 0x8A8A8A, 0xFFFFFF, 0xEDEDED);
        fill(x + 10, y + 4, 28, 7, 0xFFD54A);
        for (int k = 0; k < 5; k++) fill(x + 14, y + 17 + k * 6, 20, 1, 0x9AA0B0);
        break;
    case I_PROCS: {
        static const int hh[8] = { 8, 14, 10, 22, 16, 28, 12, 20 };
        rbox(x + 2, y + 2, 44, 44, 9, 0x0E1420, 0x2C3646, 0x151C28);
        for (int k = 0; k < 8; k++) fill(x + 7 + k * 5, y + 40 - hh[k], 3, hh[k], k > 4 ? 0xFFB020 : 0x4CD964);
        break;
    }
    case I_SYS:
        rbox(x + 2, y + 2, 44, 44, 9, 0x6A6A6A, 0xE0E0E0, 0x9C9C9C);
        fill(x + 21, y + 6, 6, 8, 0x606060); fill(x + 21, y + 34, 6, 8, 0x606060);
        fill(x + 6, y + 21, 8, 6, 0x606060); fill(x + 34, y + 21, 8, 6, 0x606060);
        fill(x + 11, y + 11, 6, 6, 0x606060); fill(x + 31, y + 11, 6, 6, 0x606060);
        fill(x + 11, y + 31, 6, 6, 0x606060); fill(x + 31, y + 31, 6, 6, 0x606060);
        disc(x + 24, y + 24, 12, 0x808080, 0x5A5A5A, 255);
        disc(x + 24, y + 24, 5, 0xE6E6E6, 0xB4B4B4, 255);
        break;
    case I_DISK:
        rbox(x + 3, y + 12, 42, 26, 6, 0x5E5E5E, 0xF0F0F0, 0xA6A6A6);
        fill(x + 9, y + 29, 22, 2, 0x707070);
        disc(x + 38, y + 30, 2, 0x70F090, 0x20B050, 255);
        break;
    case I_HOME:
        rfill(x + 6, y + 21, 36, 23, 3, 1, 1, 0x9A6B3A, 0x9A6B3A, 255);
        rfill(x + 7, y + 22, 34, 21, 2, 1, 1, 0xF6E7BC, 0xE2CE98, 255);
        for (int k = 0; k < 16; k++) fill(x + 24 - k - 2, y + 7 + k, 2 * k + 5, 1, lerp(0xE0604A, 0xA83C2C, k, 15));
        fill(x + 20, y + 30, 8, 14, 0x8B5A2B); fill(x + 20, y + 30, 8, 1, 0x5B3A1B);
        break;
    case I_PKG:
        rbox(x + 5, y + 16, 38, 28, 4, 0x7A4A1B, 0xE9B873, 0xBE8440);
        rbox(x + 3, y + 9, 42, 11, 3, 0x7A4A1B, 0xF4CD92, 0xD8A15C);
        fill(x + 21, y + 9, 6, 35, 0x3B7BE0);
        break;
    case I_FOLDER:
        rfill(x + 4, y + 8, 20, 10, 4, 1, 0, 0x3C84D0, 0x5CA2EC, 255);
        rbox(x + 3, y + 14, 42, 30, 5, 0x2F6FB8, 0x8CCBFF, 0x4A9AF0);
        break;
    default:
        rbox(x + 9, y + 3, 30, 42, 3, 0x8A8A8A, 0xFFFFFF, 0xEDEDED);
        for (int k = 0; k < 5; k++) fill(x + 14, y + 10 + k * 6, 20, 1, 0x9AA0B0);
        break;
    }
}

/* ---- desktop icons ---- */
struct dicon { char label[40]; int icon, act, arg; char path[192]; };   /* act: 0 app (arg = K_*), 1 folder, 2 file */
static struct dicon dic[MAXDI];
static int ndi, dsel = -1;
static struct files tmpf;
static void dic_add(const char *label, int ic, int act, int arg, const char *path) {
    if (ndi >= MAXDI) return;
    struct dicon *d = &dic[ndi++];
    snprintf(d->label, sizeof d->label, "%s", label);
    d->icon = ic; d->act = act; d->arg = arg;
    snprintf(d->path, sizeof d->path, "%s", path ? path : "");
}
static void desktop_rebuild(void) {
    char keep[40] = "";
    if (dsel >= 0 && dsel < ndi) snprintf(keep, sizeof keep, "%s", dic[dsel].label);
    ndi = 0;
    dic_add("Neutron HD", I_DISK, 1, 0, "/");
    dic_add("Home", I_HOME, 1, 0, "/home/user");
    dic_add("Terminal", I_TERM, 0, K_TERM, "");
    dic_add("Notepad", I_EDIT, 0, K_EDIT, "");
    snprintf(tmpf.path, sizeof tmpf.path, "/home/user");
    files_load(&tmpf);
    for (int i = 0; i < tmpf.n; i++) {
        struct fent *e = &tmpf.e[i];
        if (e->name[0] == '.') continue;
        char full[256];
        snprintf(full, sizeof full, "/home/user/%s", e->name);
        dic_add(e->name, e->dir ? I_FOLDER : I_DOC, e->dir ? 1 : 2, 0, full);
    }
    dsel = -1;
    if (keep[0]) for (int i = 0; i < ndi; i++) if (!strcmp(dic[i].label, keep)) dsel = i;
}
static void di_pos(int i, int *x, int *y) {
    int rows = (H - MENU_H - DOCK_H - 30) / 86;
    if (rows < 1) rows = 1;
    *x = W - 96 - (i / rows) * 94;
    *y = MENU_H + 10 + (i % rows) * 86;
}
static int di_at(int px, int py) {
    if (!show_icons) return -1;
    for (int i = 0; i < ndi; i++) { int x, y; di_pos(i, &x, &y); if (inr(px, py, x, y, 90, 82)) return i; }
    return -1;
}
static void draw_dicons(void) {
    if (!show_icons) return;
    for (int i = 0; i < ndi; i++) {
        int x, y; di_pos(i, &x, &y);
        int sel = i == dsel;
        if (sel) rfill(x + 14, y - 4, 62, 58, 9, 1, 1, 0xFFFFFF, 0xFFFFFF, 60);
        icon(dic[i].icon, x + 21, y);
        char lb[16]; int n = (int)strlen(dic[i].label);
        if (n > 11) { memcpy(lb, dic[i].label, 9); lb[9] = '.'; lb[10] = '.'; lb[11] = 0; n = 11; }
        else snprintf(lb, sizeof lb, "%s", dic[i].label);
        int lx = x + (90 - n * 8) / 2, ly = y + 54;
        if (sel) { rfill(lx - 4, ly - 1, n * 8 + 8, 18, 6, 1, 1, C_NAVY, C_NAVY, 255); text(lx, ly, lb, C_WHITE); }
        else { text(lx + 1, ly + 1, lb, 0x102040); text(lx, ly, lb, C_WHITE); }
    }
}
static void desktop_open(int i) {
    struct dicon *d = &dic[i];
    if (d->act == 0) open_app(d->arg);
    else if (d->act == 1) open_files(d->path);
    else open_edit(d->path);
}

/* ---- menu bar ---- */
enum { M_NEUTRON, M_FILE, M_WINDOW, M_CONTEXT };
static int ctx_x, ctx_y;
static int menu_open = -1, menu_hover = -1;
struct mi { char label[56]; int act, arg; };
static struct mi mitems[24];
static int nmi;
static void mi_add(const char *l, int act, int arg) {
    if (nmi >= 24) return;
    snprintf(mitems[nmi].label, sizeof mitems[nmi].label, "%s", l);
    mitems[nmi].act = act; mitems[nmi].arg = arg; nmi++;
}
static void build_menu(int m) {
    nmi = 0;
    if (m == M_NEUTRON || m == M_CONTEXT) {
        if (m == M_NEUTRON) {
            mi_add("About Neutron", A_ABOUT, 0); mi_add("Software...", A_PKG, 0); mi_add("", A_SEP, 0);
            mi_add("System Information", A_SYS, 0); mi_add("Activity Monitor", A_PROCS, 0); mi_add("", A_SEP, 0);
        } else {
            mi_add("New Terminal", A_TERM, 0); mi_add("New Notepad", A_EDIT, 0); mi_add("New Files Window", A_FILES, 0);
            mi_add("Software...", A_PKG, 0); mi_add("", A_SEP, 0);
        }
        mi_add("Desktop Background", A_SEP, 0);
        for (int i = 0; i < 4; i++) { char l[40]; snprintf(l, sizeof l, "%s %s", i == wall_style ? "*" : " ", walls[i].name); mi_add(l, A_WALL, i); }
        mi_add("", A_SEP, 0);
        mi_add(show_icons ? "* Show Desktop Icons" : "  Show Desktop Icons", A_ICONS, 0);
        if (m == M_NEUTRON) {
            mi_add("", A_SEP, 0); mi_add("Force Quit Window", A_FORCE, 0); mi_add("", A_SEP, 0);
            mi_add("Restart...", A_RESTART, 0); mi_add("Shut Down...", A_SHUTDOWN, 0); mi_add("Exit to Console", A_EXIT, 0);
        }
    } else if (m == M_FILE) {
        mi_add("New Terminal", A_TERM, 0); mi_add("New Files Window", A_FILES, 0); mi_add("New Notepad", A_EDIT, 0);
        mi_add("", A_SEP, 0); mi_add("Close Window", A_CLOSE, 0);
    } else {
        mi_add("Minimize", A_MIN, 0); mi_add("Zoom", A_ZOOM, 0); mi_add("", A_SEP, 0);
        int act = active_index();
        for (int i = 0; i < nwin && nmi < 15; i++) {
            char l[56];
            snprintf(l, sizeof l, "%s%s", i == act ? "* " : "  ", wins[i]->title);
            mi_add(l, A_WIN, wins[i]->seq);
        }
        if (!nwin) mi_add("(no windows)", A_SEP, 0);
    }
}
static void open_menu(int m) { menu_open = m; menu_hover = -1; if (m >= 0) build_menu(m); dirty = 1; }
static const char *app_name(void) {
    int a = active_index();
    if (a < 0) return "Neutron";
    switch (wins[a]->kind) {
    case K_TERM: return "Terminal"; case K_FILES: return "Files"; case K_EDIT: return "Notepad";
    case K_PROCS: return "Processes"; case K_SYS: return "System"; case K_PKG: return "Software"; default: return "Neutron";
    }
}
static void mtitle(int m, int *x, int *w) {
    if (m == M_CONTEXT) { *x = ctx_x; *w = 0; return; }
    if (m == M_NEUTRON) { *x = 0; *w = 36; return; }
    int nx = 44 + (int)strlen(app_name()) * 8 + 22;
    if (m == M_FILE) { *x = nx; *w = 4 * 8 + 20; return; }
    *x = nx + 4 * 8 + 20; *w = 6 * 8 + 20;
}
static int title_at(int px, int py) {
    if (py >= MENU_H) return -1;
    for (int m = 0; m < 3; m++) { int x, w; mtitle(m, &x, &w); if (px >= x && px < x + w) return m; }
    return -1;
}
static int mi_h(int i) { return mitems[i].act == A_SEP ? (mitems[i].label[0] ? 20 : 9) : 22; }
static void menu_geom(int *x, int *y, int *w, int *h) {
    int tx, tw; mtitle(menu_open, &tx, &tw);
    int mw = 170, mh = 8;
    for (int i = 0; i < nmi; i++) { int l = (int)strlen(mitems[i].label) * 8 + 44; if (l > mw) mw = l; mh += mi_h(i); }
    *x = tx + 2; *y = menu_open == M_CONTEXT ? ctx_y : MENU_H - 1; *w = mw; *h = mh;
    if (*x + *w > W) *x = W - *w;
    if (*y + *h > H - 4) *y = H - 4 - *h;
    if (*y < MENU_H - 1) *y = MENU_H - 1;
}
static int mi_at(int px, int py) {
    if (menu_open < 0) return -1;
    int gx, gy, gw, gh; menu_geom(&gx, &gy, &gw, &gh);
    if (!inr(px, py, gx, gy, gw, gh)) return -1;
    int y = gy + 4;
    for (int i = 0; i < nmi; i++) { if (py >= y && py < y + mi_h(i)) return mitems[i].act == A_SEP ? -1 : i; y += mi_h(i); }
    return -1;
}

/* ---- dock ---- */
static int dock_hov = -1;
static void dock_rect(int *x, int *y, int *w, int *h) { *w = NDOCK * DOCK_CELL + 12; *h = DOCK_H; *x = (W - *w) / 2; *y = H - DOCK_H - 6; }
static int dock_at(int px, int py) {
    int x, y, w, h; dock_rect(&x, &y, &w, &h);
    if (!inr(px, py, x, y, w, h) || px - x - 6 < 0) return -1;
    int i = (px - x - 6) / DOCK_CELL;
    return i < NDOCK ? i : -1;
}

/* ---- window frames ---- */
static void light(int cx, int cy, int act, int which, int hover) {
    static const u32 top[3] = { 0xFF8A80, 0xFFE08A, 0x8EEBA0 }, bot[3] = { 0xE0443E, 0xE1A116, 0x1FA83A }, edge[3] = { 0xB0302A, 0xB07F10, 0x188A2E };
    if (act) { disc(cx, cy, 7, edge[which], edge[which], 255); disc(cx, cy, 6, top[which], bot[which], 255); }
    else     { disc(cx, cy, 7, 0x9C9C9C, 0x9C9C9C, 255); disc(cx, cy, 6, 0xE2E2E2, 0xBEBEBE, 255); }
    rfill(cx - 4, cy - 5, 8, 4, 2, 1, 0, 0xFFFFFF, 0xFFFFFF, 70);
    if (hover) {
        u32 c = 0x3A1A1A;
        if (which == 0) for (int k = 0; k < 5; k++) { fill(cx - 2 + k, cy - 2 + k, 1, 1, c); fill(cx + 2 - k, cy - 2 + k, 1, 1, c); }
        else if (which == 1) fill(cx - 3, cy, 7, 1, c);
        else { fill(cx - 3, cy, 7, 1, c); fill(cx, cy - 3, 1, 7, c); }
    }
}
static int light_at(struct win *w, int px, int py) {             /* 0 close, 1 minimise, 2 zoom, -1 none */
    for (int k = 0; k < 3; k++) {
        int dx = px - (w->x + 14 + 20 * k), dy = py - (w->y + 12);
        if (dx * dx + dy * dy <= 64) return k;
    }
    return -1;
}
static void draw_window(struct win *w, int act) {
    int x = w->x, y = w->y, ww = w->w, hh = w->h;
    for (int k = 1; k <= 10; k++) {                               /* soft shadow: one translucent ring per step */
        int a = (act ? 54 : 30) * (10 - k) * (10 - k) / 100, ry = y - k + 7, rh = hh + 2 * k;
        hspan(x - k, ry, ww + 2 * k, 0, a); hspan(x - k, ry + rh - 1, ww + 2 * k, 0, a);
        for (int j = 1; j < rh - 1; j++) { hspan(x - k, ry + j, 1, 0, a); hspan(x + ww + k - 1, ry + j, 1, 0, a); }
    }
    rbox(x, y, ww, hh, 8, act ? 0x5C5C5C : 0x8C8C8C, C_FACE, C_FACE);
    if (act) rfill(x + 1, y + 1, ww - 2, 23, 7, 1, 0, 0xF4F4F4, 0xBEBEBE, 255);
    else     rfill(x + 1, y + 1, ww - 2, 23, 7, 1, 0, 0xF2F2F2, 0xDCDCDC, 255);
    fill(x + 1, y + 24, ww - 2, 1, act ? 0x8A8A8A : 0xB0B0B0);
    int hov = inr(mx, my, x + 4, y + 2, 62, 20);
    for (int k = 0; k < 3; k++) light(x + 14 + 20 * k, y + 12, act, k, hov);
    int tw = (int)strlen(w->title) * 8, tx = x + (ww - tw) / 2;
    if (tx < x + 70) tx = x + 70;
    set_clip(x + 70, y + 1, ww - 80, 23);
    text(tx, y + 4, w->title, act ? 0x222222 : 0x808080);
    if (w->kind != K_TERM && !w->zoom) {                             /* resize grip */
        set_clip(0, MENU_H, W, H - MENU_H);
        for (int k = 0; k < 3; k++) for (int j = 0; j <= k; j++) fill(x + ww - 5 - j * 4, y + hh - 5 - (k - j) * 4, 2, 2, 0x8A8A8A);
    }
}
static void toggle_zoom(struct win *w) {
    if (w->kind == K_TERM) return;                                /* the terminal has a fixed 80x24 grid */
    if (!w->zoom) { w->sx = w->x; w->sy = w->y; w->sw = w->w; w->sh = w->h; w->x = 0; w->y = MENU_H; w->w = W; w->h = H - MENU_H - 76; w->zoom = 1; }
    else { w->x = w->sx; w->y = w->sy; w->w = w->sw; w->h = w->sh; w->zoom = 0; }
}

static void draw_scene(void) {
    set_clip(0, 0, W, H);
    memcpy(scene, wall, (size_t)W * H * 4);
    draw_dicons();
    int act = active_index();
    for (int i = 0; i < nwin; i++) {
        struct win *w = wins[i];
        if (w->min) continue;
        set_clip(0, MENU_H, W, H - MENU_H);
        draw_window(w, i == act);
        int ox, oy, cw, ch;
        client_rect(w, &ox, &oy, &cw, &ch);
        set_clip(ox, oy, cw, ch);
        if (w->kind != K_TERM) fill(ox, oy, cw, ch, C_FACE);
        switch (w->kind) {
        case K_ABOUT: draw_about(ox, oy, cw, ch); break;
        case K_SYS:   draw_sys(ox, oy, cw, ch); break;
        case K_PROCS: draw_procs(ox, oy, cw, ch, w->d); break;
        case K_TERM:  draw_term(ox, oy, w->d, i == act); break;
        case K_FILES: draw_files(ox, oy, cw, ch, w->d); break;
        case K_PKG:   draw_pkg(ox, oy, cw, ch, w->d); break;
        case K_EDIT:  draw_edit(ox, oy, cw, ch, w->d, i == act); break;
        }
    }
    set_clip(0, 0, W, H);
    /* menu bar */
    for (int y = 0; y < MENU_H - 1; y++) fill(0, y, W, 1, lerp(0xF8F8F8, 0xD4D4D4, y, MENU_H - 2));
    fill(0, MENU_H - 1, W, 1, 0x707070);
    {
        int x, w; mtitle(M_NEUTRON, &x, &w);
        if (menu_open == M_NEUTRON) fill(x, 0, w, MENU_H - 1, C_NAVY);
        disc(18, 11, 8, 0x8FC0FF, 0x2F6FD6, 255);
        rfill(13, 4, 10, 6, 3, 1, 0, 0xFFFFFF, 0xFFFFFF, 80);
        text(14, 4, "N", C_WHITE);
        const char *nm = app_name();
        text(44, 4, nm, C_BLACK); text(45, 4, nm, C_BLACK);
        static const char *lab[3] = { "", "File", "Window" };
        for (int m = 1; m < 3; m++) {
            mtitle(m, &x, &w);
            if (menu_open == m) fill(x, 0, w, MENU_H - 1, C_NAVY);
            text(x + 10, 4, lab[m], menu_open == m ? C_WHITE : C_BLACK);
        }
        long t = time(0) % 86400; char clk[16];
        snprintf(clk, sizeof clk, "%02ld:%02ld", t / 3600, t / 60 % 60);
        text(W - 56, 4, clk, C_BLACK);
    }
    /* dock */
    {
        int dx, dy, dw, dh; dock_rect(&dx, &dy, &dw, &dh);
        rfill(dx - 1, dy - 1, dw + 2, dh + 2, 15, 1, 1, 0xFFFFFF, 0xFFFFFF, 90);
        rfill(dx, dy, dw, dh, 14, 1, 1, 0xD8E8FF, 0x7FA2DC, 150);
        rfill(dx + 2, dy + 1, dw - 4, 18, 12, 1, 0, 0xFFFFFF, 0xFFFFFF, 60);
        for (int i = 0; i < NDOCK; i++) {
            int ix = dx + 6 + i * DOCK_CELL + 5, iy = dy + 6;
            if (i == dock_hov) { iy -= 4; }
            icon(dock_apps[i].icon, ix, iy);
            if (find_kind(dock_apps[i].kind)) disc(ix + 24, dy + dh - 5, 2, 0x203050, 0x203050, 255);
        }
        if (dock_hov >= 0) {
            const char *n = dock_apps[dock_hov].name;
            int tw = (int)strlen(n) * 8 + 20, lx = dx + 6 + dock_hov * DOCK_CELL + DOCK_CELL / 2 - tw / 2, ly = dy - 32;
            rfill(lx, ly, tw, 22, 7, 1, 1, 0x30384A, 0x10141C, 215);
            text(lx + 10, ly + 3, n, C_WHITE);
        }
    }
    /* drop-down menu */
    if (menu_open >= 0) {
        int gx, gy, gw, gh; menu_geom(&gx, &gy, &gw, &gh);
        blend(gx + 4, gy + 5, gw, gh, 0x000000, 60);
        rfill(gx, gy, gw, gh, 7, 0, 1, 0x7A7A7A, 0x7A7A7A, 255);
        rfill(gx + 1, gy, gw - 2, gh - 1, 6, 0, 1, 0xF7F7F7, 0xF7F7F7, 255);
        int y = gy + 4;
        for (int i = 0; i < nmi; i++) {
            if (mitems[i].act == A_SEP) {
                if (mitems[i].label[0]) text(gx + 14, y, mitems[i].label, C_DARK);
                else fill(gx + 8, y + 4, gw - 16, 1, 0xC4C4C4);
            } else {
                int hot = i == menu_hover;
                if (hot) fill(gx + 4, y, gw - 8, 22, C_NAVY);
                text(gx + 16, y + 3, mitems[i].label, hot ? C_WHITE : C_BLACK);
            }
            y += mi_h(i);
        }
    }
}

/* ================= mouse cursor ================= */
static const char *cursor_art[19] = {
    "X          ", "XX         ", "X.X        ", "X..X       ", "X...X      ", "X....X     ",
    "X.....X    ", "X......X   ", "X.......X  ", "X........X ", "X.....XXXXX", "X..X..X    ",
    "X.X X..X   ", "XX  X..X   ", "X    X..X  ", "     X..X  ", "      X..X ", "      X..X ", "       XX  "
};
static void flip(void) {                                         /* copy only the changed pixels to the screen */
    for (int y = 0; y < H; y++) {
        u32 *a = scene + (size_t)y * W, *b = shown + (size_t)y * W;
        int x0 = 0, x1 = W - 1;
        while (x0 < W && a[x0] == b[x0]) x0++;
        if (x0 == W) continue;
        while (a[x1] == b[x1]) x1--;
        size_t n = (size_t)(x1 - x0 + 1);
        memcpy(fb + (size_t)y * pitch + x0, a + x0, n * 4);
        memcpy(b + x0, a + x0, n * 4);
    }
}
static void erase_cursor(int mx, int my) {
    for (int j = 0; j < 19 && my + j < H; j++)
        for (int i = 0; i < 11 && mx + i < W; i++)
            fb[(size_t)(my + j) * pitch + mx + i] = shown[(size_t)(my + j) * W + mx + i];
}
static void put_cursor(int mx, int my) {
    for (int j = 0; j < 19; j++)
        for (int i = 0; i < 11; i++) {
            char c = cursor_art[j][i];
            if (c == ' ' || mx + i >= W || my + j >= H) continue;
            fb[(size_t)(my + j) * pitch + mx + i] = c == 'X' ? 0x000000 : 0xFFFFFF;
        }
}

/* ================= input handling ================= */
static int running = 1, buttons, drag = -1, drag_mode, dox, doy;
static unsigned long title_ms;
static struct win *title_win;
static unsigned long last_click_ms, last_di_ms;
static int last_di = -1;
static struct win *last_click_win;

static void run_action(int act, int arg) {
    int a = active_index();
    switch (act) {
    case A_TERM: open_app(K_TERM); break;
    case A_FILES: open_files(NULL); break;
    case A_EDIT: open_app(K_EDIT); break;
    case A_PROCS: open_app(K_PROCS); break;
    case A_SYS: open_app(K_SYS); break;
    case A_ABOUT: open_app(K_ABOUT); break;
    case A_PKG: open_app(K_PKG); break;
    case A_WALL: if (arg >= 0 && arg < 4) { wall_style = arg; make_wall(); cfg_save(); } break;
    case A_ICONS: show_icons = !show_icons; dsel = -1; cfg_save(); break;
    case A_FORCE: if (a >= 0) close_win(a); break;
    case A_RESTART:
        for (int i = nwin - 1; i >= 0; i--) close_win(i);
        sync();
        syscall(169, 0xFEE1DEAD, 0, 0x01234567, 0);
        break;
    case A_CLOSE: if (a >= 0) close_win(a); break;
    case A_MIN: if (a >= 0) wins[a]->min = 1; break;
    case A_ZOOM: if (a >= 0) toggle_zoom(wins[a]); break;
    case A_WIN: for (int i = 0; i < nwin; i++) if (wins[i]->seq == arg) { show_win(wins[i]); break; } break;
    case A_EXIT: running = 0; break;
    case A_SHUTDOWN:
        for (int i = nwin - 1; i >= 0; i--) close_win(i);
        sync();
        syscall(169, 0xFEE1DEAD, 0, 0x4321FEDC, 0);
        break;
    }
    dirty = 1;
}

static void files_open_sel(struct win *w, struct files *f) {
    if (f->sel < 0 || f->sel >= f->n) return;
    struct fent *e = &f->e[f->sel];
    char np[256];
    if (e->dir) {
        if (!strcmp(e->name, "..")) {
            char *sl = strrchr(f->path, '/');
            if (sl && sl != f->path) *sl = 0; else strcpy(f->path, "/");
        } else {
            snprintf(np, sizeof np, "%s%s%s", f->path, strcmp(f->path, "/") ? "/" : "", e->name);
            snprintf(f->path, sizeof f->path, "%s", np);
        }
        files_load(f);
        (void)w;
    } else {
        snprintf(np, sizeof np, "%s%s%s", f->path, strcmp(f->path, "/") ? "/" : "", e->name);
        open_edit(np);
    }
}

static void app_click(struct win *w, int lx, int ly, int cw, int ch, int dbl) {
    switch (w->kind) {
    case K_PROCS: {
        struct procs *s = w->d;
        int listh = ch - 46;
        if (inr(lx, ly, cw - 120, ch - 34, 112, 26)) {
            if (s->sel >= 0 && s->p[s->sel].pid > 1 && s->p[s->sel].pid != getpid()) { kill(s->p[s->sel].pid, SIGTERM); procs_refresh(s); }
        } else if (inr(lx, ly, 8, 8 + 16, cw - 16, listh - 20)) {
            int i = (ly - 8 - 16) / 16;
            s->sel = i < s->n ? i : -1;
        }
        break;
    }
    case K_FILES: {
        struct files *f = w->d;
        int rows = (ch - 42 - 4) / ROWH;
        if (inr(lx, ly, 6, 6, 40, 24)) {
            f->sel = 0;
            if (f->n && !strcmp(f->e[0].name, "..")) files_open_sel(w, f);
        } else if (inr(lx, ly, 50, 6, 56, 24)) {
            snprintf(f->path, sizeof f->path, "/home/user"); files_load(f); f->lastidx = -1;
        } else if (f->n > rows && lx >= cw - 21 && ly >= 38) {            /* scroll bar: page up / page down */
            f->top += ly - 38 < (ch - 46) * f->top / (f->n - rows ? f->n - rows : 1) ? -rows : rows;
            if (f->top > f->n - rows) f->top = f->n - rows;
            if (f->top < 0) f->top = 0;
        } else if (ly >= 38) {
            int i = f->top + (ly - 38) / ROWH;
            if (i < f->n && (ly - 38) / ROWH < rows) {
                f->sel = i;
                if (dbl && f->lastidx == i) files_open_sel(w, f);
                f->lastidx = i;
            }
        }
        break;
    }
    case K_PKG: pkg_click(w, lx, ly, cw, ch); break;
    case K_EDIT: {
        struct edit *e = w->d;
        int rows = (ch - 22) / 16;
        int r = (ly - 5) / 16, c = (lx - 6) / 8;
        if (r < 0 || r >= rows || c < 0) break;
        int p = e->top;
        for (int k = 0; k < r; k++) { int le = line_end(e, p); if (le >= e->len) { p = -1; break; } p = le + 1; }
        if (p < 0) { e->pos = e->len; break; }
        int le = line_end(e, p);
        e->pos = p + c < le ? p + c : le;
        break;
    }
    }
}
static void app_key(struct win *w, int ch) {
    switch (w->kind) {
    case K_TERM: term_send(w->d, ch); break;
    case K_EDIT: edit_key(w->d, ch); win_title(w, "Notepad - ", strrchr(((struct edit *)w->d)->path, '/') + 1, ((struct edit *)w->d)->mod); break;
    case K_FILES: {
        struct files *f = w->d;
        int rows = (w->h - 6 - TITLE_H - 42 - 4) / ROWH;
        if (ch == K_UP && f->sel > 0) f->sel--;
        else if (ch == K_DOWN && f->sel < f->n - 1) f->sel++;
        else if (ch == K_PGUP) f->sel = f->sel > 10 ? f->sel - 10 : 0;
        else if (ch == K_PGDN) f->sel = f->sel + 10 < f->n ? f->sel + 10 : f->n - 1;
        else if (ch == '\n') files_open_sel(w, f);
        else if (ch == 127 || ch == 8) { f->sel = 0; if (f->n && !strcmp(f->e[0].name, "..")) files_open_sel(w, f); }
        if (f->sel < f->top) f->top = f->sel;
        if (f->sel >= f->top + rows) f->top = f->sel - rows + 1;
        break;
    }
    case K_PKG: {
        struct pkgs *s = w->d;
        int rows = (w->h - 6 - TITLE_H - 140 - 24) / ROWH;
        if (ch == K_UP && s->sel > 0) s->sel--;
        else if (ch == K_DOWN && s->sel < s->n - 1) s->sel++;
        if (s->sel < s->top) s->top = s->sel;
        if (rows > 0 && s->sel >= s->top + rows) s->top = s->sel - rows + 1;
        break;
    }
    case K_PROCS: {
        struct procs *s = w->d;
        if (ch == K_UP && s->sel > 0) s->sel--;
        else if (ch == K_DOWN && s->sel < s->n - 1) s->sel++;
        break;
    }
    }
}

static void handle_key(struct input_event *e) {
    int rel = e->a & 1, ext = (e->a & 2) != 0, code = e->code;
    if (!ext && (code == 0x2A || code == 0x36)) { m_shift = !rel; return; }
    if (code == 0x1D) { m_ctrl = !rel; return; }
    if (code == 0x38) { m_alt = !rel; return; }
    if (!ext && code == 0x3A) { if (!rel) m_caps = !m_caps; return; }
    if (rel) return;
    dirty = 1;
    if (ext && (code == 0x5B || code == 0x5C)) { open_menu(menu_open >= 0 ? -1 : M_NEUTRON); return; }   /* Windows key */
    if (m_ctrl && m_alt && code == 0x0E) { running = 0; return; }                      /* Ctrl+Alt+Backspace */
    if (m_alt && !ext && code == 0x0F) {                                               /* Alt+Tab */
        for (int i = 0; i < nwin; i++) if (!wins[i]->min) { raise_win(i); break; }
        return;
    }
    if (menu_open >= 0) {
        int k = translate(code, ext);
        if (!ext && code == 0x01) open_menu(-1);
        else if (k == K_LEFT && menu_open < 3) open_menu((menu_open + 2) % 3);
        else if (k == K_RIGHT && menu_open < 3) open_menu((menu_open + 1) % 3);
        else if (k == K_DOWN || k == K_UP) {
            int d = k == K_DOWN ? 1 : -1, i = menu_hover;
            for (int n = 0; n < nmi; n++) { i = (i + d + nmi) % nmi; if (mitems[i].act != A_SEP) break; }
            menu_hover = i;
        } else if (k == '\n' && menu_hover >= 0) { int a2 = mitems[menu_hover].act, g = mitems[menu_hover].arg; open_menu(-1); run_action(a2, g); }
        return;
    }
    int ch = translate(code, ext);
    int a = active_index();
    if (a >= 0 && wins[a]->kind == K_TERM) {
        struct term *t = wins[a]->d;
        int vis = t->sbn < SB ? t->sbn : SB;
        if (m_shift && (ch == K_PGUP || ch == K_PGDN)) {
            t->sboff += ch == K_PGUP ? 12 : -12;
            if (t->sboff > vis) t->sboff = vis;
            if (t->sboff < 0) t->sboff = 0;
            return;
        }
        if (ch) t->sboff = 0;
    }
    if (ch && a >= 0) app_key(wins[a], ch);
}

static void rpress(void) {                                           /* right button: desktop context menu */
    dirty = 1;
    if (menu_open >= 0) { open_menu(-1); return; }
    if (my < MENU_H) return;
    int x, y, w, h; dock_rect(&x, &y, &w, &h);
    if (inr(mx, my, x, y, w, h)) return;
    for (int i = nwin - 1; i >= 0; i--) if (!wins[i]->min && inr(mx, my, wins[i]->x, wins[i]->y, wins[i]->w, wins[i]->h)) return;
    ctx_x = mx; ctx_y = my;
    open_menu(M_CONTEXT);
}
static void dock_click(int i) {
    int kind = dock_apps[i].kind;
    for (int k = nwin - 1; k >= 0; k--)
        if (wins[k]->kind == kind) { show_win(wins[k]); return; }
    open_app(kind);
}
static void press(void) {
    dirty = 1;
    if (menu_open >= 0) {
        int it = mi_at(mx, my);
        if (it >= 0) { int a = mitems[it].act, g = mitems[it].arg; open_menu(-1); run_action(a, g); return; }
        int t = title_at(mx, my);
        if (t >= 0 && t != menu_open) { open_menu(t); return; }
        open_menu(-1);
        return;
    }
    if (my < MENU_H) { int t = title_at(mx, my); if (t >= 0) open_menu(t); return; }
    {
        int x, y, w, h; dock_rect(&x, &y, &w, &h);
        if (inr(mx, my, x, y, w, h)) { int i = dock_at(mx, my); if (i >= 0) dock_click(i); return; }
    }
    for (int i = nwin - 1; i >= 0; i--) {
        struct win *w = wins[i];
        if (w->min || !inr(mx, my, w->x, w->y, w->w, w->h)) continue;
        int lt = light_at(w, mx, my);
        if (lt == 0) { close_win(i); return; }
        if (lt == 1) { w->min = 1; return; }
        if (lt == 2) { raise_win(i); toggle_zoom(w); return; }
        raise_win(i);
        w = wins[nwin - 1];
        if (w->kind != K_TERM && !w->zoom && inr(mx, my, w->x + w->w - 18, w->y + w->h - 18, 18, 18)) {
            drag = nwin - 1; drag_mode = 1; dox = w->w - mx; doy = w->h - my; return;
        }
        if (my < w->y + 3 + TITLE_H) {
            unsigned long tm = now_ms();
            if (w == title_win && tm - title_ms < 450) { toggle_zoom(w); title_win = 0; return; }
            title_win = w; title_ms = tm;
            drag = nwin - 1; drag_mode = 0; dox = mx - w->x; doy = my - w->y; return;
        }
        int ox, oy, cw, ch;
        client_rect(w, &ox, &oy, &cw, &ch);
        unsigned long t = now_ms();
        int dbl = (w == last_click_win && t - last_click_ms < 450);
        last_click_ms = t; last_click_win = w;
        app_click(w, mx - ox, my - oy, cw, ch, dbl);
        return;
    }
    int di = di_at(mx, my);
    if (di >= 0) {
        unsigned long t = now_ms();
        if (di == last_di && t - last_di_ms < 450) { desktop_open(di); last_di = -1; }
        else { last_di = di; last_di_ms = t; }
        dsel = di;
    } else dsel = -1;
}

int main(void) {
    fb_fd = open("/dev/fb0", O_RDWR);
    in_fd = open("/dev/input", O_RDONLY | 04000);                /* O_NONBLOCK */
    if (fb_fd < 0 || in_fd < 0) { fprintf(stderr, "nwm: cannot open /dev/fb0 or /dev/input\n"); return 1; }
    struct fb_info fi;
    if (syscall(16, fb_fd, FB_GETINFO, (long)&fi, 0) < 0) { fprintf(stderr, "nwm: no framebuffer\n"); return 1; }
    W = (int)fi.width; H = (int)fi.height; pitch = (int)(fi.pitch / 4);
    scene = malloc((size_t)W * H * 4);
    shown = calloc((size_t)W * H, 4);
    wall = malloc((size_t)W * H * 4);
    if (!scene || !shown || !wall) { fprintf(stderr, "nwm: out of memory\n"); return 1; }
    if (syscall(16, fb_fd, FB_MAP, 0, 0) < 0) { fprintf(stderr, "nwm: cannot map the framebuffer\n"); return 1; }
    fb = (u32 *)USER_FB;
    syscall(72, fb_fd, 2, 1, 0); syscall(72, in_fd, 2, 1, 0);     /* children must not inherit these */
    syscall(16, in_fd, INPUT_GRAB, 0, 0);

    signal(SIGPIPE, SIG_IGN);
    cfg_load();
    make_wall();
    desktop_rebuild();
    open_app(K_TERM);
    mx = W / 2; my = H / 2;
    int pmx = mx, pmy = my;
    draw_scene(); flip(); put_cursor(mx, my);
    long last_tick = time(0);
    unsigned long last_reap = 0;

    while (running) {
        struct input_event ev[32];
        int busy = 0;
        ssize_t n = read(in_fd, ev, sizeof ev);
        if (n > 0) {
            busy = 1;
            for (int k = 0; k < n / (ssize_t)sizeof ev[0] && running; k++) {
                struct input_event *e = &ev[k];
                if (e->type == 1) handle_key(e);
                else if (e->type == 2) {
                    mx += e->dx; my += e->dy;
                    if (mx < 0) mx = 0;
                    if (my < 0) my = 0;
                    if (mx >= W) mx = W - 1;
                    if (my >= H) my = H - 1;
                    int left = e->a & 1, was = buttons & 1, wasr = buttons & 2;
                    buttons = e->a;
                    if (menu_open >= 0) {
                        int h = mi_at(mx, my); if (h != menu_hover) { menu_hover = h; dirty = 1; }
                        int t = title_at(mx, my); if (t >= 0 && t != menu_open && !left) open_menu(t);
                    }
                    { int dh = dock_at(mx, my); if (dh != dock_hov) { dock_hov = dh; dirty = 1; } }
                    if ((e->a & 2) && !wasr) rpress();
                    if (left && !was) press();
                    else if (!left) drag = -1;
                    if (drag >= 0 && left && drag_mode == 1) {
                        struct win *w = wins[drag];
                        w->w = mx + dox; w->h = my + doy;
                        if (w->w < 320) w->w = 320;
                        if (w->h < 200) w->h = 200;
                        if (w->x + w->w > W + 200) w->w = W + 200 - w->x;
                        if (w->y + w->h > H + 200) w->h = H + 200 - w->y;
                        dirty = 1;
                    } else if (drag >= 0 && left) {
                        struct win *w = wins[drag];
                        w->x = mx - dox; w->y = my - doy;
                        if (w->zoom) { w->zoom = 0; w->w = w->sw; w->h = w->sh; }
                        if (w->y < MENU_H) w->y = MENU_H;
                        if (w->y > H - 40) w->y = H - 40;
                        if (w->x < 80 - w->w) w->x = 80 - w->w;
                        if (w->x > W - 80) w->x = W - 80;
                        dirty = 1;
                    }
                }
            }
        }
        /* terminal output */
        for (int i = 0; i < nwin; i++) {
            if (wins[i]->kind != K_TERM) continue;
            struct term *t = wins[i]->d;
            u8 buf[1024];
            for (int rounds = 0; rounds < 8; rounds++) {
                ssize_t r = read(t->master, buf, sizeof buf);
                if (r <= 0) break;
                for (ssize_t b = 0; b < r; b++) t_feed(t, buf[b]);
                dirty = 1; busy = 1;
            }
        }
        /* terminals whose shell exited close themselves */
        unsigned long nowm = now_ms();
        if (nowm - last_reap > 300) {
            last_reap = nowm;
            for (int i = nwin - 1; i >= 0; i--)
                if (wins[i]->kind == K_TERM) {
                    struct term *t = wins[i]->d;
                    int st;
                    if (waitpid(t->pid, &st, WNOHANG) == t->pid) { t->pid = 0; close_win(i); dirty = 1; }
                }
        }
        long now = time(0);
        if (now != last_tick) {
            last_tick = now; dirty = 1;
            desktop_rebuild();
            for (int i = 0; i < nwin; i++) if (wins[i]->kind == K_PROCS) procs_refresh(wins[i]->d);
        }
        if (dirty || mx != pmx || my != pmy) {
            erase_cursor(pmx, pmy);
            if (dirty) { draw_scene(); flip(); dirty = 0; }
            put_cursor(mx, my);
            pmx = mx; pmy = my;
        } else if (!busy) {
            usleep(8000);
        }
    }
    for (int i = nwin - 1; i >= 0; i--) close_win(i);
    return 0;
}
