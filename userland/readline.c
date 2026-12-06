/* readline.c - a small line editor with the GNU readline / history API that
 * the shell uses: readline(), history list + file, rl_replace_line() etc.
 * Keys: arrows, Home/End/Delete, Ctrl+A/E/B/F/K/U/W/L/D/P/N/T, Backspace.
 * Prompt may contain \001 ... \002 markers around non-printing sequences. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <termios.h>
#include <readline/readline.h>
#include <readline/history.h>

int rl_catch_signals = 1;
int history_base = 1, history_length = 0;
static HIST_ENTRY **hist;
static int hist_max = -1;

void using_history(void) {}
void stifle_history(int n) { hist_max = n; }
static void hist_drop_oldest(void) {
    free(hist[0]->line); free(hist[0]);
    for (int i = 1; i < history_length; i++) hist[i - 1] = hist[i];
    history_length--;
}
void add_history(const char *line) {
    if (!line || !*line) return;
    if (hist_max >= 0) while (history_length >= hist_max && history_length) hist_drop_oldest();
    if (hist_max == 0) return;
    HIST_ENTRY **h = realloc(hist, (size_t)(history_length + 1) * sizeof *h);
    if (!h) return;
    hist = h;
    HIST_ENTRY *e = calloc(1, sizeof *e);
    if (!e) return;
    e->line = strdup(line);
    hist[history_length++] = e;
}
HIST_ENTRY *history_get(int n) {
    int i = n - history_base;
    return (i >= 0 && i < history_length) ? hist[i] : NULL;
}
HIST_ENTRY **history_list(void) { return hist; }
int read_history(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return errno ? errno : -1;
    char *line = NULL; size_t cap = 0; ssize_t n;
    while ((n = getline(&line, &cap, f)) >= 0) {
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        add_history(line);
    }
    free(line);
    fclose(f);
    return 0;
}
int write_history(const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return errno ? errno : -1;
    for (int i = 0; i < history_length; i++) { fputs(hist[i]->line, f); fputc('\n', f); }
    fclose(f);
    return 0;
}

/* ------------------------------------------------------------------ */
/* editing state (global so a signal handler can call rl_redisplay)    */
/* ------------------------------------------------------------------ */
static char  *buf;
static size_t blen, bcap, cur;
static const char *the_prompt = "";
static int active;

static int is_cont(unsigned char c) { return (c & 0xC0) == 0x80; }

static void out(const char *s, size_t n) {
    while (n) {
        ssize_t r = write(1, s, n);
        if (r < 0) { if (errno == EINTR) continue; return; }
        s += r; n -= (size_t)r;
    }
}
static void outs(const char *s) { out(s, strlen(s)); }

static int prompt_width(void) {
    int w = 0, hidden = 0;
    for (const char *p = the_prompt; *p; p++) {
        if (*p == '\001') hidden = 1;
        else if (*p == '\002') hidden = 0;
        else if (!hidden && !is_cont((unsigned char)*p)) w++;
    }
    return w;
}
static void put_prompt(void) {
    for (const char *p = the_prompt; *p; p++) if (*p != '\001' && *p != '\002') out(p, 1);
}

void rl_redisplay(void) {
    if (!active) return;
    outs("\r");
    put_prompt();
    out(buf, blen);
    outs("\033[K\r");
    int col = prompt_width();
    for (size_t i = 0; i < cur; i++) if (!is_cont((unsigned char)buf[i])) col++;
    if (col) { char t[24]; snprintf(t, sizeof t, "\033[%dC", col); outs(t); }
}
int rl_on_new_line(void) { return 0; }
static int ensure(size_t n) {
    if (n + 1 <= bcap) return 0;
    size_t nc = bcap ? bcap * 2 : 256;
    while (nc < n + 1) nc *= 2;
    char *b = realloc(buf, nc);
    if (!b) return -1;
    buf = b; bcap = nc;
    return 0;
}
void rl_replace_line(const char *text, int clear_undo) {
    (void)clear_undo;
    size_t n = strlen(text);
    if (ensure(n) < 0) return;
    memcpy(buf, text, n + 1);
    blen = cur = n;
}
static void insert(const char *s, size_t n) {
    if (ensure(blen + n) < 0) return;
    memmove(buf + cur + n, buf + cur, blen - cur + 1);
    memcpy(buf + cur, s, n);
    cur += n; blen += n;
}
static void erase(size_t from, size_t to) {          /* remove [from, to) */
    memmove(buf + from, buf + to, blen - to + 1);
    blen -= to - from;
    cur = from;
}
static size_t prev_char(size_t i) { while (i > 0 && is_cont((unsigned char)buf[--i])) ; return i; }
static size_t next_char(size_t i) { if (i < blen) i++; while (i < blen && is_cont((unsigned char)buf[i])) i++; return i; }

static int getkey(void) {
    unsigned char c;
    for (;;) {
        ssize_t r = read(0, &c, 1);
        if (r == 1) return c;
        if (r == 0) return -1;
        if (errno == EINTR) { rl_redisplay(); continue; }   /* e.g. SIGINT: handler reset the line */
        return -1;
    }
}

char *readline(const char *prompt) {
    the_prompt = prompt ? prompt : "";
    if (!isatty(0)) {                                        /* piped input: no editing */
        char *line = NULL; size_t cap = 0;
        ssize_t n = getline(&line, &cap, stdin);
        if (n < 0) { free(line); return NULL; }
        if (n && line[n - 1] == '\n') line[n - 1] = 0;
        return line;
    }
    struct termios old, raw;
    tcgetattr(0, &old);
    raw = old;
    raw.c_lflag &= ~(unsigned)(ICANON | ECHO);
    raw.c_iflag &= ~(unsigned)ICRNL;
    tcsetattr(0, 0, &raw);

    if (ensure(0) < 0) return NULL;
    buf[0] = 0; blen = cur = 0;
    int hpos = history_length;                              /* == history_length: the line being typed */
    char *saved = NULL;
    active = 1;
    rl_redisplay();
    char *result = NULL;

    for (;;) {
        int c = getkey();
        if (c < 0) { if (!blen) { outs("\n"); break; } continue; }
        if (c == '\r' || c == '\n') {
            outs("\n");
            result = strdup(buf);
            break;
        }
        if (c == 4) {                                       /* Ctrl+D */
            if (!blen) { outs("\n"); break; }
            if (cur < blen) erase(cur, next_char(cur));
        } else if (c == 127 || c == 8) {                    /* Backspace */
            if (cur > 0) erase(prev_char(cur), cur);
        } else if (c == 1) cur = 0;                         /* Ctrl+A */
        else if (c == 5) cur = blen;                        /* Ctrl+E */
        else if (c == 2) cur = prev_char(cur);              /* Ctrl+B */
        else if (c == 6) cur = next_char(cur);              /* Ctrl+F */
        else if (c == 11) erase(cur, blen);                 /* Ctrl+K */
        else if (c == 21) erase(0, cur);                    /* Ctrl+U */
        else if (c == 23) {                                 /* Ctrl+W */
            size_t i = cur;
            while (i > 0 && buf[i - 1] == ' ') i--;
            while (i > 0 && buf[i - 1] != ' ') i--;
            erase(i, cur);
        } else if (c == 12) { outs("\033[H\033[2J"); }      /* Ctrl+L */
        else if (c == 20) {                                 /* Ctrl+T: swap */
            if (cur > 0 && blen >= 2) {
                if (cur == blen) cur = prev_char(cur);
                size_t a = prev_char(cur), b = next_char(cur);
                char t[16]; size_t l1 = cur - a, l2 = b - cur;
                if (l1 + l2 < sizeof t) {
                    memcpy(t, buf + a, l1); memmove(buf + a, buf + cur, l2); memcpy(buf + a + l2, t, l1);
                    cur = b;
                }
            }
        } else if (c == 16 || c == 14) {                    /* Ctrl+P / Ctrl+N */
            goto history_move_key;
        } else if (c == 27) {
            int c1 = getkey();
            if (c1 == '[' || c1 == 'O') {
                int c2 = getkey();
                int num = 0;
                while (c2 >= '0' && c2 <= '9') { num = num * 10 + (c2 - '0'); c2 = getkey(); }
                if (c2 == 'A') { c = 16; goto history_move_key; }
                else if (c2 == 'B') { c = 14; goto history_move_key; }
                else if (c2 == 'C') cur = next_char(cur);
                else if (c2 == 'D') cur = prev_char(cur);
                else if (c2 == 'H') cur = 0;
                else if (c2 == 'F') cur = blen;
                else if (c2 == '~') {
                    if (num == 1 || num == 7) cur = 0;
                    else if (num == 4 || num == 8) cur = blen;
                    else if (num == 3 && cur < blen) erase(cur, next_char(cur));
                }
            }
        } else if (c >= 32 || c == '\t') {
            char ch = (char)c;
            insert(&ch, 1);
        }
        rl_redisplay();
        continue;

    history_move_key:
        if (c == 16 && hpos > 0) {
            if (hpos == history_length) { free(saved); saved = strdup(buf); }
            hpos--;
            rl_replace_line(hist[hpos]->line, 0);
        } else if (c == 14 && hpos < history_length) {
            hpos++;
            rl_replace_line(hpos == history_length ? (saved ? saved : "") : hist[hpos]->line, 0);
        }
        rl_redisplay();
    }
    active = 0;
    free(saved);
    tcsetattr(0, 0, &old);
    return result;
}
