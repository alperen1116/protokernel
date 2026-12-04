/* tty.c - PS/2 keyboard (IRQ 1) and the terminal line discipline
 *
 * Canonical mode (default): line editing in the kernel, a read() returns one line.
 * Raw mode (ICANON off, used by readline): bytes are delivered as typed; arrow keys
 * and friends arrive as ANSI escape sequences ("\033[A" ...).
 * Ctrl+C sends SIGINT to the foreground process group, Ctrl+D is end-of-file.
 */
#include "kernel.h"

/* Linux termios flag bits */
#define ISIG   0x0001
#define ICANON 0x0002
#define ECHO   0x0008
#define ICRNL  0x0100

struct ktermios { u32 iflag, oflag, cflag, lflag; u8 line; u8 cc[19]; };
struct kwinsize { u16 row, col, xpix, ypix; };

static struct ktermios tio;
int tty_fg_pgid;

#define INQ 1024
static u8  inq[INQ];
static u32 inq_r, inq_w;
static u8  line[256];
static int line_len;
static int eof_flag;
static char tty_chan;                       /* sleep channel */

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

void tty_init(void) {
    memset(&tio, 0, sizeof tio);
    tio.iflag = ICRNL | 0x400;              /* ICRNL | IXON */
    tio.oflag = 0x5;                        /* OPOST | ONLCR */
    tio.cflag = 0xBF;                       /* CS8 | CREAD | B38400 */
    tio.lflag = ISIG | ICANON | ECHO | 0x30 | 0x8000; /* + ECHOE | ECHOK | IEXTEN */
    tio.cc[0] = 3;                          /* VINTR  = Ctrl+C */
    tio.cc[1] = 28;                         /* VQUIT  = Ctrl+\ */
    tio.cc[2] = 127;                        /* VERASE = DEL */
    tio.cc[3] = 21;                         /* VKILL  = Ctrl+U */
    tio.cc[4] = 4;                          /* VEOF   = Ctrl+D */
    tio.cc[6] = 1;                          /* VMIN   = 1 */
    inq_r = inq_w = 0; line_len = 0; eof_flag = 0;
}

static void q_push(u8 c) {
    if (inq_w - inq_r < INQ) inq[inq_w++ % INQ] = c;
}

static void commit_line(void) {
    for (int i = 0; i < line_len; i++) q_push(line[i]);
    line_len = 0;
    wakeup(&tty_chan);
}

static void tty_input(u8 c) {
    if ((tio.iflag & ICRNL) && c == '\r') c = '\n';

    if (tio.lflag & ISIG) {
        if (c == tio.cc[0]) {               /* Ctrl+C */
            if (tio.lflag & ICANON) { if (tio.lflag & ECHO) puts("^C\n"); line_len = 0; }
            sig_send_pgrp(tty_fg_pgid, 2);
            return;
        }
        if (c == tio.cc[1]) {               /* Ctrl+\ */
            if (tio.lflag & ICANON) line_len = 0;
            sig_send_pgrp(tty_fg_pgid, 3);
            return;
        }
    }

    if (tio.lflag & ICANON) {
        if (c == 127 || c == 8) {
            if (line_len > 0) { line_len--; if (tio.lflag & ECHO) puts("\b \b"); }
            return;
        }
        if (c == tio.cc[3]) {               /* Ctrl+U: erase the line */
            while (line_len > 0) { line_len--; if (tio.lflag & ECHO) puts("\b \b"); }
            return;
        }
        if (c == tio.cc[4]) {               /* Ctrl+D */
            if (line_len == 0) { eof_flag = 1; wakeup(&tty_chan); }
            else commit_line();
            return;
        }
        if (c == '\n') {
            if (tio.lflag & ECHO) putc('\n');
            if (line_len < (int)sizeof line) line[line_len++] = '\n';
            commit_line();
            return;
        }
        if (c < 32 && c != '\t') return;
        if (line_len < (int)sizeof line - 1) {
            line[line_len++] = c;
            if (tio.lflag & ECHO) putc((char)c);
        }
        return;
    }

    q_push(c);                              /* raw mode */
    if ((tio.lflag & ECHO) && (c >= 32 || c == '\n' || c == '\t')) putc((char)c);
    wakeup(&tty_chan);
}

static void tty_input_seq(const char *s) {
    if (tio.lflag & ICANON) return;         /* cursor keys are meaningless in line mode */
    while (*s) q_push((u8)*s++);
    wakeup(&tty_chan);
}

void kbd_irq(void) {
    static int e0, shl, shr, ctrl, caps;
    for (;;) {
        u8 st = inb(0x64);
        if (!(st & 1)) break;
        u8 sc = inb(0x60);
        if (st & 0x20) continue;            /* mouse byte */
        if (sc == 0xE0) { e0 = 1; continue; }
        int rel = sc & 0x80;
        u8 code = sc & 0x7F;
        int ext = e0;
        e0 = 0;

        if (code == 0x2A && !ext) { shl = !rel; continue; }
        if (code == 0x36 && !ext) { shr = !rel; continue; }
        if (code == 0x1D)         { ctrl = !rel; continue; }
        if (code == 0x3A && !ext) { if (!rel) caps = !caps; continue; }
        if (rel) continue;

        if (ext) {
            switch (code) {
            case 0x48: tty_input_seq("\033[A"); break;
            case 0x50: tty_input_seq("\033[B"); break;
            case 0x4D: tty_input_seq("\033[C"); break;
            case 0x4B: tty_input_seq("\033[D"); break;
            case 0x47: tty_input_seq("\033[H"); break;
            case 0x4F: tty_input_seq("\033[F"); break;
            case 0x53: tty_input_seq("\033[3~"); break;
            case 0x52: tty_input_seq("\033[2~"); break;
            case 0x49: tty_input_seq("\033[5~"); break;
            case 0x51: tty_input_seq("\033[6~"); break;
            case 0x1C: tty_input('\n'); break;
            case 0x35: tty_input('/'); break;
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
        if (ch) tty_input((u8)ch);
    }
}

s64 tty_read(void *buf, u64 n) {
    if (n == 0) return 0;
    for (;;) {
        if (inq_w != inq_r) break;
        if (eof_flag) { eof_flag = 0; return 0; }
        if (sig_interrupted()) return -EINTR;
        sleep_on(&tty_chan);
    }
    u8 *out = buf;
    u64 got = 0;
    while (got < n && inq_w != inq_r) {
        u8 c = inq[inq_r++ % INQ];
        out[got++] = c;
        if ((tio.lflag & ICANON) && c == '\n') break;
    }
    return (s64)got;
}

s64 tty_write(const void *buf, u64 n) {
    const u8 *p = buf;
    for (u64 i = 0; i < n; i++) putc((char)p[i]);
    return (s64)n;
}

int tty_ioctl(u64 req, u64 arg) {
    switch (req) {
    case 0x5401: case 0x5402: case 0x5403: case 0x5404: {   /* TCGETS / TCSETS / TCSETSW / TCSETSF */
        if (!uptr_ok(arg, sizeof tio)) return -EFAULT;
        if (req == 0x5401) { memcpy((void *)arg, &tio, sizeof tio); return 0; }
        memcpy(&tio, (void *)arg, sizeof tio);
        if (req == 0x5404) { inq_r = inq_w = 0; line_len = 0; }
        return 0;
    }
    case 0x5413: {                                          /* TIOCGWINSZ */
        if (!uptr_ok(arg, sizeof(struct kwinsize))) return -EFAULT;
        struct kwinsize ws = { (u16)rows, (u16)cols, 0, 0 };
        memcpy((void *)arg, &ws, sizeof ws);
        return 0;
    }
    case 0x540F:                                            /* TIOCGPGRP */
        if (!uptr_ok(arg, 4)) return -EFAULT;
        *(int *)arg = tty_fg_pgid;
        return 0;
    case 0x5410:                                            /* TIOCSPGRP */
        if (!uptr_ok(arg, 4)) return -EFAULT;
        tty_fg_pgid = *(int *)arg;
        return 0;
    case 0x540E:                                            /* TIOCSCTTY */
        return 0;
    }
    return -EINVAL;
}
