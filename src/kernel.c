/* kernel.c - protokernel 0.2
 *  - konsol: VBE framebuffer (8x16 BIOS fontu) ya da VGA metin modu (yedek)
 *  - COM1 seri cikti, PS/2 klavye (polling)
 *  - bellekte calisan dizin yapisi (RAM dosya sistemi) ve kucuk kabuk
 */
typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;

/* ---------- libc'siz temel fonksiyonlar ---------- */
void *memset(void *d, int c, u32 n) { u8 *p = d; while (n--) *p++ = (u8)c; return d; }
void *memcpy(void *d, const void *s, u32 n) {
    u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d;
}
void *memmove(void *d, const void *s, u32 n) {
    u8 *a = d; const u8 *b = s;
    if (a < b) { while (n--) *a++ = *b++; }
    else       { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static void scpy(char *d, const char *s) { while ((*d++ = *s++)) { } }
static int streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

/* ---------- port G/C ---------- */
static inline void outb(u16 port, u8 v) {
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}
static inline u8 inb(u16 port) {
    u8 v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

/* ---------- onyukleyiciden gelen bilgi (stage2.asm) ---------- */
struct bootinfo {
    u32 magic;              /* 'PRK1' = grafik modu aktif */
    u32 fb;
    u16 pitch, w, h;
    u8  bpp;
} __attribute__((packed));
#define BOOTINFO ((volatile struct bootinfo *)0x9000)
#define BOOT_GFX 0x314B5250u
#define FONT     ((const u8 *)0x8000)      /* 256 karakter x 16 bayt */
#define BOOTLOG_LEN (*(volatile u16 *)(0x9000 + 18))  /* stage2 gunlugu: uzunluk */
#define BOOTLOG     ((const volatile char *)0x9600)   /*                 tampon  */

/* ---------- konsol ---------- */
#define VGA      ((volatile u16 *)0xB8000)
#define MAXCOLS  240                       /* 1920 / 8  */
#define MAXROWS  75                        /* 1200 / 16 */

static int gfx;
static volatile u32 *fb;
static u32 pitch32;
static int cols = 80, rows = 25;
static int cur_x, cur_y;
static int cur_dx = -1, cur_dy = -1;       /* imlecin cizili oldugu hucre */
static u8  color = 0x07;                   /* VGA ozniteligi: arka<<4 | on */
static u32 scr_w, scr_h;

static u16 shadow[MAXCOLS * MAXROWS];      /* olmasi gereken ekran */
static u16 drawn[MAXCOLS * MAXROWS];       /* gercekte cizilen ekran */

static const u32 pal[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF
};

static void draw_cell(int x, int y, u16 cell) {
    u8 ch = cell & 0xFF, at = cell >> 8;
    u32 fgc = pal[at & 15], bgc = pal[at >> 4];
    const u8 *g = FONT + ch * 16;
    volatile u32 *dst = fb + (u32)(y * 16) * pitch32 + (u32)(x * 8);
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
    if (cur_dx >= 0) {                      /* eski imleci sil */
        int o = cur_dy * cols + cur_dx;
        draw_cell(cur_dx, cur_dy, shadow[o]);
        drawn[o] = shadow[o];
    }
    int i = cur_y * cols + cur_x;
    u16 c = shadow[i];
    u8 at = c >> 8;
    at = (u8)((at << 4) | (at >> 4));       /* renkleri ters cevir */
    draw_cell(cur_x, cur_y, (u16)((at << 8) | (c & 0xFF)));
    drawn[i] = 0xFFFF;                      /* sonraki flush'ta duzelsin */
    cur_dx = cur_x; cur_dy = cur_y;
}

static void clear_screen(void) {
    u16 blank = (u16)((color << 8) | ' ');
    if (gfx) {
        for (int i = 0; i < cols * rows; i++) shadow[i] = blank;
        flush();
    } else {
        for (int i = 0; i < cols * rows; i++) VGA[i] = blank;
    }
    cur_x = cur_y = 0;
    cursor_update();
}

static void scroll(void) {
    u16 blank = (u16)((color << 8) | ' ');
    if (gfx) {
        memmove(shadow, shadow + cols, (u32)(rows - 1) * cols * 2);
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
        fb = (volatile u32 *)b->fb;
        pitch32 = b->pitch / 4;
        scr_w = b->w; scr_h = b->h;
        cols = b->w / 8;  if (cols > MAXCOLS) cols = MAXCOLS;
        rows = b->h / 16; if (rows > MAXROWS) rows = MAXROWS;
        for (int i = 0; i < MAXCOLS * MAXROWS; i++) drawn[i] = 0xFFFF;
    }
}

/* ---------- seri port (COM1, hata ayiklama icin) ---------- */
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

/* ---------- cikti ---------- */
static void putc(char c) {
    if (c == '\n') serial_putc('\r');
    serial_putc(c);

    if (c == '\n') {
        cur_x = 0; cur_y++;
    } else if (c == '\r') {
        cur_x = 0;
    } else if (c == '\b') {
        if (cur_x > 0) cur_x--;
        put_cell(cur_x, cur_y, ' ');
    } else {
        put_cell(cur_x, cur_y, (u8)c);
        if (++cur_x >= cols) { cur_x = 0; cur_y++; }
    }
    if (cur_y >= rows) scroll();
    cursor_update();
}

static void puts(const char *s) {
    while (*s) putc(*s++);
}

static void put_dec(u32 v) {
    char t[11]; int n = 0;
    if (!v) { putc('0'); return; }
    while (v) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n) putc(t[--n]);
}

/* ---------- klavye (scancode set 1, US duzeni) ---------- */
static const char km_lo[58] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b', '\t',
    'q','w','e','r','t','y','u','i','o','p','[',']', '\n', 0,
    'a','s','d','f','g','h','j','k','l',';','\'','`', 0, '\\',
    'z','x','c','v','b','n','m',',','.','/', 0, '*', 0, ' '
};
static const char km_hi[58] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b', '\t',
    'Q','W','E','R','T','Y','U','I','O','P','{','}', '\n', 0,
    'A','S','D','F','G','H','J','K','L',':','"','~', 0, '|',
    'Z','X','C','V','B','N','M','<','>','?', 0, '*', 0, ' '
};

static int shift;

static char getc(void) {
    for (;;) {
        if (!(inb(0x64) & 1)) continue;
        u8 sc = inb(0x60);
        if (sc == 0x2A || sc == 0x36) { shift = 1; continue; }
        if (sc == 0xAA || sc == 0xB6) { shift = 0; continue; }
        if (sc & 0x80) continue;            /* tus birakma */
        if (sc >= 58) continue;
        char c = shift ? km_hi[sc] : km_lo[sc];
        if (c) return c;
    }
}

/* ============================================================
 * RAM dosya sistemi: dizinler + kucuk dosyalar
 * ============================================================ */
#define FS_MAX    64
#define NAME_MAX  15
#define DATA_MAX  255

struct node {
    char name[NAME_MAX + 1];
    u8   used, dir;
    u16  size;
    int  parent;
    char data[DATA_MAX + 1];
};

static struct node fs[FS_MAX];
static int cwd;                             /* 0 = kok dizin "/" */

static int fs_child(int dir, const char *name) {
    for (int i = 1; i < FS_MAX; i++)
        if (fs[i].used && fs[i].parent == dir && streq(fs[i].name, name)) return i;
    return -1;
}

/* yol -> dugum numarasi (yoksa -1). "/", ".", ".." ve goreli yollari destekler */
static int fs_resolve(const char *path) {
    int cur = (path[0] == '/') ? 0 : cwd;
    char part[NAME_MAX + 2];
    const char *p = path;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        int n = 0;
        while (*p && *p != '/') { if (n < NAME_MAX + 1) part[n++] = *p; p++; }
        part[n] = 0;
        if (n > NAME_MAX) return -1;
        if (streq(part, ".")) continue;
        if (streq(part, "..")) { cur = fs[cur].parent; continue; }
        if (!fs[cur].dir) return -1;
        cur = fs_child(cur, part);
        if (cur < 0) return -1;
    }
    return cur;
}

/* yeni dosya/dizin olustur. hata: -1 ust dizin yok, -2 var, -3 dolu, -4 gecersiz ad */
static int fs_create(const char *path, int dir) {
    char tmp[96];
    u32 n = slen(path);
    if (n == 0 || n >= sizeof tmp) return -4;
    scpy(tmp, path);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = 0;      /* sondaki '/' at */

    int parent;
    char *leaf = tmp;
    int slash = -1;
    for (int i = 0; tmp[i]; i++) if (tmp[i] == '/') slash = i;
    if (slash < 0) parent = cwd;
    else if (slash == 0) { parent = 0; leaf = tmp + 1; }
    else { tmp[slash] = 0; parent = fs_resolve(tmp); leaf = tmp + slash + 1; }

    if (parent < 0 || !fs[parent].dir) return -1;
    u32 ln = slen(leaf);
    if (ln == 0 || ln > NAME_MAX || streq(leaf, ".") || streq(leaf, "..")) return -4;
    if (fs_child(parent, leaf) >= 0) return -2;
    for (int i = 1; i < FS_MAX; i++) {
        if (fs[i].used) continue;
        memset(&fs[i], 0, sizeof fs[i]);
        scpy(fs[i].name, leaf);
        fs[i].used = 1; fs[i].dir = (u8)dir; fs[i].parent = parent;
        return i;
    }
    return -3;
}

static void fs_path(int i, char *out) {
    char tmp[256];
    int pos = 255;
    tmp[pos] = 0;
    if (i == 0) { out[0] = '/'; out[1] = 0; return; }
    while (i != 0 && pos > 20) {
        int n = (int)slen(fs[i].name);
        pos -= n; memcpy(tmp + pos, fs[i].name, (u32)n);
        tmp[--pos] = '/';
        i = fs[i].parent;
    }
    scpy(out, tmp + pos);
}

static void fs_init(void) {
    memset(fs, 0, sizeof fs);
    fs[0].used = 1; fs[0].dir = 1; fs[0].parent = 0; fs[0].name[0] = '/';
    static const char *dirs[] = { "/bin", "/dev", "/etc", "/home", "/home/user", "/tmp" };
    for (u32 i = 0; i < sizeof dirs / sizeof dirs[0]; i++) fs_create(dirs[i], 1);
    int m = fs_create("/etc/motd", 0);
    if (m > 0) { scpy(fs[m].data, "protokernel'e hosgeldin!"); fs[m].size = (u16)slen(fs[m].data); }
    cwd = fs_resolve("/home/user");
}

static void fs_err(int e) {
    switch (e) {
    case -1: puts("hata: ust dizin yok\n"); break;
    case -2: puts("hata: zaten var\n"); break;
    case -3: puts("hata: dosya sistemi dolu\n"); break;
    default: puts("hata: gecersiz ad\n"); break;
    }
}

static void fs_tree(int dir, int depth) {
    for (int i = 1; i < FS_MAX; i++) {
        if (!fs[i].used || fs[i].parent != dir) continue;
        for (int d = 0; d < depth; d++) puts("  ");
        puts(fs[i].name);
        if (fs[i].dir) { putc('/'); putc('\n'); fs_tree(i, depth + 1); }
        else putc('\n');
    }
}

/* ---------- kabuk ---------- */
#define LINE_MAX 128

static void cmd_help(void) {
    puts("Komutlar:\n"
         "  help            bu listeyi goster\n"
         "  clear           ekrani temizle\n"
         "  echo ..         yazdir\n"
         "  info            cekirdek ve ekran bilgisi\n"
         "  pwd             bulundugun dizin\n"
         "  ls [yol]        dizini listele\n"
         "  cd [yol]        dizin degistir (cd = ev dizini, cd / = kok)\n"
         "  mkdir <yol>     dizin olustur\n"
         "  touch <yol>     bos dosya olustur\n"
         "  write <dosya> <metin>   dosyaya yaz\n"
         "  cat <dosya>     dosyayi goster\n"
         "  rm <yol>        dosya veya bos dizini sil\n"
         "  tree            dizin agacini goster\n"
         "  reboot          yeniden baslat\n"
         "  halt            CPU'yu durdur\n");
}

static int tokenize(char *line, char **argv, int max) {
    int n = 0;
    while (*line) {
        while (*line == ' ') line++;
        if (!*line) break;
        if (n < max) argv[n++] = line;
        while (*line && *line != ' ') line++;
        if (*line) *line++ = 0;
    }
    return n;
}

static const char *rest_after(const char *s, int k) {
    while (k--) { while (*s == ' ') s++; while (*s && *s != ' ') s++; }
    while (*s == ' ') s++;
    return s;
}

static void run(char *line) {
    char orig[LINE_MAX];
    char *av[8];
    scpy(orig, line);
    int ac = tokenize(line, av, 8);
    if (!ac) return;
    const char *c = av[0];

    if (streq(c, "help")) cmd_help();
    else if (streq(c, "clear")) clear_screen();
    else if (streq(c, "echo")) { puts(rest_after(orig, 1)); putc('\n'); }
    else if (streq(c, "info")) {
        puts("protokernel 0.2 | i386 korumali mod | yukleme adresi 0x10800\n");
        if (gfx) {
            puts("ekran: framebuffer ");
            put_dec(scr_w); putc('x'); put_dec(scr_h); puts("x32, ");
            put_dec((u32)cols); putc('x'); put_dec((u32)rows); puts(" karakter\n");
        } else {
            puts("ekran: VGA metin modu 80x25 (VBE bulunamadi)\n");
        }
    }
    else if (streq(c, "pwd")) { char p[256]; fs_path(cwd, p); puts(p); putc('\n'); }
    else if (streq(c, "ls")) {
        int n = fs_resolve(ac > 1 ? av[1] : ".");
        if (n < 0) { puts("hata: yol yok\n"); return; }
        if (!fs[n].dir) { puts(fs[n].name); putc('\n'); return; }
        int any = 0;
        for (int i = 1; i < FS_MAX; i++) {
            if (!fs[i].used || fs[i].parent != n) continue;
            if (fs[i].dir) color = 0x09;
            puts(fs[i].name);
            if (fs[i].dir) putc('/');
            color = 0x07;
            puts("  ");
            any = 1;
        }
        if (any) putc('\n');
    }
    else if (streq(c, "cd")) {
        int n = ac > 1 ? fs_resolve(av[1]) : fs_resolve("/home/user");
        if (n < 0) puts("hata: yol yok\n");
        else if (!fs[n].dir) puts("hata: dizin degil\n");
        else cwd = n;
    }
    else if (streq(c, "mkdir")) {
        if (ac < 2) puts("kullanim: mkdir <yol>\n");
        else { int r = fs_create(av[1], 1); if (r < 0) fs_err(r); }
    }
    else if (streq(c, "touch")) {
        if (ac < 2) puts("kullanim: touch <yol>\n");
        else if (fs_resolve(av[1]) < 0) { int r = fs_create(av[1], 0); if (r < 0) fs_err(r); }
    }
    else if (streq(c, "write")) {
        if (ac < 3) { puts("kullanim: write <dosya> <metin>\n"); return; }
        int n = fs_resolve(av[1]);
        if (n < 0) { n = fs_create(av[1], 0); if (n < 0) { fs_err(n); return; } }
        if (fs[n].dir) { puts("hata: bu bir dizin\n"); return; }
        const char *t = rest_after(orig, 2);
        u32 len = slen(t); if (len > DATA_MAX) len = DATA_MAX;
        memcpy(fs[n].data, t, len); fs[n].data[len] = 0; fs[n].size = (u16)len;
    }
    else if (streq(c, "cat")) {
        if (ac < 2) { puts("kullanim: cat <dosya>\n"); return; }
        int n = fs_resolve(av[1]);
        if (n < 0) puts("hata: dosya yok\n");
        else if (fs[n].dir) puts("hata: bu bir dizin\n");
        else { puts(fs[n].data); putc('\n'); }
    }
    else if (streq(c, "rm")) {
        if (ac < 2) { puts("kullanim: rm <yol>\n"); return; }
        int n = fs_resolve(av[1]);
        if (n < 0) { puts("hata: yol yok\n"); return; }
        if (n == 0 || n == cwd) { puts("hata: bu dizin silinemez\n"); return; }
        if (fs[n].dir)
            for (int i = 1; i < FS_MAX; i++)
                if (fs[i].used && fs[i].parent == n) { puts("hata: dizin bos degil\n"); return; }
        fs[n].used = 0;
    }
    else if (streq(c, "tree")) { puts("/\n"); fs_tree(0, 1); }
    else if (streq(c, "reboot")) {
        outb(0x64, 0xFE);                   /* klavye denetleyicisiyle reset */
        for (;;) __asm__ volatile("hlt");
    }
    else if (streq(c, "halt")) {
        puts("Sistem durduruldu.\n");
        for (;;) __asm__ volatile("cli; hlt");
    }
    else { puts("bilinmeyen komut: "); puts(c); putc('\n'); }
}

/* ---------- acilis gunlugu (verbose boot) ---------- */
extern char __bss_start[], __bss_end[];

static void klog(const char *s) {
    color = 0x0B; puts("[kernel] "); color = 0x07;
    puts(s);
}

static void replay_bootlog(void) {          /* boot.asm + stage2 satirlari */
    u16 n = BOOTLOG_LEN;
    if (n > 2000) n = 2000;
    for (u16 i = 0; i < n; i++) putc(BOOTLOG[i]);
}

void kmain(void) {
    serial_init();
    console_init();
    clear_screen();
    replay_bootlog();

    klog("32-bit korumali moda gecildi, cekirdek 0x10800 adresinde\n");
    klog(".bss temizlendi: "); put_dec((u32)(__bss_end - __bss_start)); puts(" bayt\n");
    klog("seri port COM1 hazir (38400 baud, 8N1)\n");
    if (gfx) {
        klog("konsol: framebuffer ");
        put_dec(scr_w); putc('x'); put_dec(scr_h); puts("x32, ");
        put_dec((u32)cols); putc('x'); put_dec((u32)rows); puts(" karakter\n");
    } else {
        klog("konsol: VGA metin modu 80x25\n");
    }
    fs_init();
    int used = 0;
    for (int i = 0; i < FS_MAX; i++) if (fs[i].used) used++;
    klog("RAM dosya sistemi hazir: "); put_dec((u32)used);
    puts(" dugum, calisma dizini /home/user\n");
    klog("klavye: PS/2, tarama kodu seti 1 (polling)\n");
    klog("kabuk baslatiliyor\n\n");

    color = 0x0A;
    puts("protokernel 0.2\n");
    color = 0x07;
    puts("Cekirdek basariyla yuklendi (32-bit korumali mod).\n"
         "Komutlar icin 'help' yazin.\n\n");

    char buf[LINE_MAX];
    int len;

    for (;;) {
        char p[256];
        fs_path(cwd, p);
        color = 0x0B; puts(p); puts("> "); color = 0x07;
        len = 0;
        for (;;) {
            char c = getc();
            if (c == '\n') { putc('\n'); break; }
            if (c == '\b') {
                if (len > 0) { len--; putc('\b'); }
            } else if (c >= ' ' && len < LINE_MAX - 1) {
                buf[len++] = c;
                putc(c);
            }
        }
        buf[len] = 0;
        run(buf);
    }
}
