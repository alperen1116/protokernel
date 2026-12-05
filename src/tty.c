/* tty.c - PS/2 keyboard (IRQ 1), the terminal line discipline and pseudo terminals (pty)
 *
 * Canonical mode (default): line editing in the kernel, a read() returns one line.
 * Raw mode (ICANON off, used by readline): bytes are delivered as typed; arrow keys
 * and friends arrive as ANSI escape sequences ("\033[A" ...).
 * Ctrl+C sends SIGINT to the foreground process group, Ctrl+D is end-of-file.
 *
 * ttys[0] is the console. ttys[1..NPTY] are pseudo terminals: a window system opens
 * /dev/ptmxN (master, claim it with PTY_CLAIM), a program opens /dev/ptsN (slave).
 * Bytes written to the master are "typed keys"; bytes written to the slave are
 * "screen output" that the master reads back.
 */
#include "kernel.h"

/* Linux termios flag bits */
#define ISIG   0x0001
#define ICANON 0x0002
#define ECHO   0x0008
#define ICRNL  0x0100

struct ktermios { u32 iflag, oflag, cflag, lflag; u8 line; u8 cc[19]; };
struct kwinsize { u16 row, col, xpix, ypix; };


#define NPTY 4
#define INQ  1024
#define OUTQ 8192

struct tty {
    struct ktermios tio;
    int  fg_pgid;
    u8   inq[INQ];  u32 inq_r, inq_w;
    u8   line[256]; int line_len;
    int  eof_flag;
    char chan;                              /* readers of the slave/console sleep here */
    int  pty;                               /* -1 console, else pty index */
    u8   outq[OUTQ]; u32 out_r, out_w;      /* pty only: slave output waiting for the master */
    char out_chan, out_space;
    int  owner;                             /* pty only: pid of the master's owner, 0 = free */
    u16  rows, cols;
};
static struct tty ttys[1 + NPTY];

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

static void tty_reset(struct tty *t) {
    int pty = t->pty, owner = t->owner;
    memset(t, 0, sizeof *t);
    t->pty = pty; t->owner = owner;
    t->tio.iflag = ICRNL | 0x400;           /* ICRNL | IXON */
    t->tio.oflag = 0x5;                     /* OPOST | ONLCR */
    t->tio.cflag = 0xBF;                    /* CS8 | CREAD | B38400 */
    t->tio.lflag = ISIG | ICANON | ECHO | 0x30 | 0x8000; /* + ECHOE | ECHOK | IEXTEN */
    t->tio.cc[0] = 3;                       /* VINTR  = Ctrl+C */
    t->tio.cc[1] = 28;                      /* VQUIT  = Ctrl+\ */
    t->tio.cc[2] = 127;                     /* VERASE = DEL */
    t->tio.cc[3] = 21;                      /* VKILL  = Ctrl+U */
    t->tio.cc[4] = 4;                       /* VEOF   = Ctrl+D */
    t->tio.cc[6] = 1;                       /* VMIN   = 1 */
    t->rows = 25; t->cols = 80;
}

void tty_init(void) {
    for (int i = 0; i < 1 + NPTY; i++) { memset(&ttys[i], 0, sizeof ttys[i]); ttys[i].pty = i - 1; tty_reset(&ttys[i]); }
}

void tty_console_setsid(int pid) { ttys[0].fg_pgid = pid; }

/* ---- output of a tty: the screen for the console, the master's queue for a pty ---- */
static int out_push(struct tty *t, u8 c) {
    if (t->out_w - t->out_r >= OUTQ) return 0;
    t->outq[t->out_w++ % OUTQ] = c;
    return 1;
}
static void t_putc(struct tty *t, char c) {             /* never blocks (used for echo) */
    if (t->pty < 0) { putc(c); return; }
    if (c == '\n' && (t->tio.oflag & 4)) out_push(t, '\r');
    out_push(t, (u8)c);
    wakeup(&t->out_chan);
}
static void t_puts(struct tty *t, const char *s) { while (*s) t_putc(t, *s++); }

static void q_push(struct tty *t, u8 c) {
    if (t->inq_w - t->inq_r < INQ) t->inq[t->inq_w++ % INQ] = c;
}

static void commit_line(struct tty *t) {
    for (int i = 0; i < t->line_len; i++) q_push(t, t->line[i]);
    t->line_len = 0;
    wakeup(&t->chan);
}

static void tty_input(struct tty *t, u8 c) {
    struct ktermios *tio = &t->tio;
    if ((tio->iflag & ICRNL) && c == '\r') c = '\n';

    if (tio->lflag & ISIG) {
        if (c == tio->cc[0]) {              /* Ctrl+C */
            if (tio->lflag & ICANON) { if (tio->lflag & ECHO) t_puts(t, "^C\n"); t->line_len = 0; }
            sig_send_pgrp(t->fg_pgid, 2);
            return;
        }
        if (c == tio->cc[1]) {              /* Ctrl+\ */
            if (tio->lflag & ICANON) t->line_len = 0;
            sig_send_pgrp(t->fg_pgid, 3);
            return;
        }
    }

    if (tio->lflag & ICANON) {
        if (c == 127 || c == 8) {
            if (t->line_len > 0) { t->line_len--; if (tio->lflag & ECHO) t_puts(t, "\b \b"); }
            return;
        }
        if (c == tio->cc[3]) {              /* Ctrl+U: erase the line */
            while (t->line_len > 0) { t->line_len--; if (tio->lflag & ECHO) t_puts(t, "\b \b"); }
            return;
        }
        if (c == tio->cc[4]) {              /* Ctrl+D */
            if (t->line_len == 0) { t->eof_flag = 1; wakeup(&t->chan); }
            else commit_line(t);
            return;
        }
        if (c == '\n') {
            if (tio->lflag & ECHO) t_putc(t, '\n');
            if (t->line_len < (int)sizeof t->line) t->line[t->line_len++] = '\n';
            commit_line(t);
            return;
        }
        if (c < 32 && c != '\t') return;
        if (t->line_len < (int)sizeof t->line - 1) {
            t->line[t->line_len++] = c;
            if (tio->lflag & ECHO) t_putc(t, (char)c);
        }
        return;
    }

    q_push(t, c);                           /* raw mode */
    if ((tio->lflag & ECHO) && (c >= 32 || c == '\n' || c == '\t')) t_putc(t, (char)c);
    wakeup(&t->chan);
}

static void tty_input_seq(struct tty *t, const char *s) {
    if (t->tio.lflag & ICANON) return;      /* cursor keys are meaningless in line mode */
    while (*s) q_push(t, (u8)*s++);
    wakeup(&t->chan);
}

void kbd_irq(void) {
    static int e0, shl, shr, ctrl, caps;
    struct tty *t = &ttys[0];
    for (;;) {
        u8 st = inb(0x64);
        if (!(st & 1)) break;
        u8 sc = inb(0x60);
        if (st & 0x20) break;               /* mouse byte: left for mouse_irq() */
        if (sc == 0xE0) { e0 = 1; continue; }
        int rel = sc & 0x80;
        u8 code = sc & 0x7F;
        int ext = e0;
        e0 = 0;

        if (input_grabbed()) {              /* a graphical program wants raw key events */
            input_push_key(code, (u8)((rel ? 1 : 0) | (ext ? 2 : 0)));
            continue;
        }

        if (code == 0x2A && !ext) { shl = !rel; continue; }
        if (code == 0x36 && !ext) { shr = !rel; continue; }
        if (code == 0x1D)         { ctrl = !rel; continue; }
        if (code == 0x3A && !ext) { if (!rel) caps = !caps; continue; }
        if (rel) continue;

        if (ext) {
            switch (code) {
            case 0x48: tty_input_seq(t, "\033[A"); break;
            case 0x50: tty_input_seq(t, "\033[B"); break;
            case 0x4D: tty_input_seq(t, "\033[C"); break;
            case 0x4B: tty_input_seq(t, "\033[D"); break;
            case 0x47: tty_input_seq(t, "\033[H"); break;
            case 0x4F: tty_input_seq(t, "\033[F"); break;
            case 0x53: tty_input_seq(t, "\033[3~"); break;
            case 0x52: tty_input_seq(t, "\033[2~"); break;
            case 0x49: tty_input_seq(t, "\033[5~"); break;
            case 0x51: tty_input_seq(t, "\033[6~"); break;
            case 0x1C: tty_input(t, '\n'); break;
            case 0x35: tty_input(t, '/'); break;
            }
            continue;
        }

        if (code >= 58) continue;
        char ch = (shl || shr) ? km_hi[code] : km_lo[code];
        if (caps && ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'))) ch ^= 0x20;
        if (ctrl) {
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 1);
            else if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 1);
            else if (ch == '\\') ch = 28;
            else if (ch == '[') ch = 27;
            else if (ch == ' ') ch = 0;
            else continue;
            if (ch == 0) continue;
        }
        if (ch) tty_input(t, (u8)ch);
    }
}

/* ---- slave / console side ---- */
s64 tty_read(int idx, void *buf, u64 n) {
    struct tty *t = &ttys[idx];
    if (n == 0) return 0;
    for (;;) {
        if (t->inq_w != t->inq_r) break;
        if (t->eof_flag) { t->eof_flag = 0; return 0; }
        if (sig_interrupted()) return -EINTR;
        sleep_on(&t->chan);
    }
    u8 *out = buf;
    u64 got = 0;
    while (got < n && t->inq_w != t->inq_r) {
        u8 c = t->inq[t->inq_r++ % INQ];
        out[got++] = c;
        if ((t->tio.lflag & ICANON) && c == '\n') break;
    }
    return (s64)got;
}

s64 tty_write(int idx, const void *buf, u64 n) {
    struct tty *t = &ttys[idx];
    const u8 *p = buf;
    if (t->pty < 0) { for (u64 i = 0; i < n; i++) putc((char)p[i]); return (s64)n; }
    for (u64 i = 0; i < n; i++) {
        while (t->out_w - t->out_r + 2 > OUTQ) {            /* master is slow: wait for space */
            wakeup(&t->out_chan);
            if (sig_interrupted()) return i ? (s64)i : -EINTR;
            sleep_on(&t->out_space);
        }
        if (p[i] == '\n' && (t->tio.oflag & 4)) out_push(t, '\r');
        out_push(t, p[i]);
    }
    wakeup(&t->out_chan);
    return (s64)n;
}

int tty_ioctl(int idx, u64 req, u64 arg) {
    struct tty *t = &ttys[idx];
    switch (req) {
    case 0x5401: case 0x5402: case 0x5403: case 0x5404: {   /* TCGETS / TCSETS / TCSETSW / TCSETSF */
        if (!uptr_ok(arg, sizeof t->tio)) return -EFAULT;
        if (req == 0x5401) { memcpy((void *)arg, &t->tio, sizeof t->tio); return 0; }
        memcpy(&t->tio, (void *)arg, sizeof t->tio);
        if (req == 0x5404) { t->inq_r = t->inq_w = 0; t->line_len = 0; }
        return 0;
    }
    case 0x5413: {                                          /* TIOCGWINSZ */
        if (!uptr_ok(arg, sizeof(struct kwinsize))) return -EFAULT;
        struct kwinsize ws = { (u16)(t->pty < 0 ? rows : t->rows), (u16)(t->pty < 0 ? cols : t->cols), 0, 0 };
        memcpy((void *)arg, &ws, sizeof ws);
        return 0;
    }
    case 0x5414: {                                          /* TIOCSWINSZ */
        if (!uptr_ok(arg, sizeof(struct kwinsize))) return -EFAULT;
        struct kwinsize *ws = (struct kwinsize *)arg;
        t->rows = ws->row; t->cols = ws->col;
        return 0;
    }
    case 0x540F:                                            /* TIOCGPGRP */
        if (!uptr_ok(arg, 4)) return -EFAULT;
        *(int *)arg = t->fg_pgid;
        return 0;
    case 0x5410:                                            /* TIOCSPGRP */
        if (!uptr_ok(arg, 4)) return -EFAULT;
        t->fg_pgid = *(int *)arg;
        return 0;
    case 0x540E:                                            /* TIOCSCTTY */
        return 0;
    }
    return -EINVAL;
}

/* ---- master side of a pty ---- */
s64 pty_master_read(int i, void *buf, u64 n, int nonblock) {
    struct tty *t = &ttys[1 + i];
    while (t->out_w == t->out_r) {
        if (nonblock) return -EAGAIN;
        if (sig_interrupted()) return -EINTR;
        sleep_on(&t->out_chan);
    }
    u8 *o = buf;
    u64 got = 0;
    while (got < n && t->out_w != t->out_r) o[got++] = t->outq[t->out_r++ % OUTQ];
    wakeup(&t->out_space);
    return (s64)got;
}

s64 pty_master_write(int i, const void *buf, u64 n) {
    struct tty *t = &ttys[1 + i];
    const u8 *p = buf;
    for (u64 k = 0; k < n; k++) tty_input(t, p[k]);
    return (s64)n;
}

int pty_ioctl(int i, u64 req, u64 arg) {
    struct tty *t = &ttys[1 + i];
    if (req == PTY_CLAIM) {
        if (t->owner) return -EBUSY;
        tty_reset(t);
        t->owner = cur->pid;
        return 0;
    }
    if (req == PTY_RELEASE) { t->owner = 0; wakeup(&t->chan); return 0; }
    return tty_ioctl(1 + i, req, arg);
}

void pty_release(int pid) {
    for (int i = 1; i <= NPTY; i++) if (ttys[i].owner == pid) ttys[i].owner = 0;
}
