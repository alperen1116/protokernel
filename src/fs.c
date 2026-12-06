/* fs.c - in-memory filesystem: directories, files with growable data, device nodes,
 *        and the initrd loader. Everything lives in RAM; nothing is written to disk.
 */
#include "kernel.h"

struct inode fs_nodes[FS_MAX];
#define N fs_nodes

#define MAX_FILE_SIZE (8UL << 20)           /* 8 MB per file */

extern char __image_end[];

static int child_of(int dir, const char *name) {
    for (int i = 1; i < FS_MAX; i++)
        if (N[i].type != FT_FREE && N[i].parent == dir && strcmp(N[i].name, name) == 0) return i;
    return -1;
}

int fs_lookup(int cwd, const char *path) {
    if (!path[0]) return -ENOENT;
    int cur = (path[0] == '/') ? 0 : cwd;
    char part[FS_NAME_MAX + 2];
    const char *p = path;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        int n = 0;
        while (*p && *p != '/') { if (n < FS_NAME_MAX + 1) part[n++] = *p; p++; }
        part[n] = 0;
        if (n > FS_NAME_MAX) return -ENAMETOOLONG;
        if (!strcmp(part, ".")) continue;
        if (!strcmp(part, "..")) { cur = N[cur].parent; continue; }
        if (N[cur].type != FT_DIR) return -ENOTDIR;
        cur = child_of(cur, part);
        if (cur < 0) return -ENOENT;
    }
    return cur;
}

/* split "a/b/c" into parent directory node and leaf name; returns 0 or -errno */
static int split_path(int cwd, const char *path, int *parent, char *leaf) {
    char tmp[FS_PATH_MAX];
    u64 n = strlen(path);
    if (n == 0) return -ENOENT;
    if (n >= sizeof tmp) return -ENAMETOOLONG;
    strcpy(tmp, path);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = 0;
    int slash = -1;
    for (int i = 0; tmp[i]; i++) if (tmp[i] == '/') slash = i;
    const char *l = tmp;
    if (slash < 0) *parent = cwd;
    else if (slash == 0) { *parent = 0; l = tmp + 1; }
    else {
        tmp[slash] = 0;
        int p = fs_lookup(cwd, tmp);
        if (p < 0) return p;
        *parent = p;
        l = tmp + slash + 1;
    }
    if (N[*parent].type != FT_DIR) return -ENOTDIR;
    u64 ln = strlen(l);
    if (ln == 0 || !strcmp(l, ".") || !strcmp(l, "..")) return -EINVAL;
    if (ln > FS_NAME_MAX) return -ENAMETOOLONG;
    strcpy(leaf, l);
    return 0;
}

int fs_create(int cwd, const char *path, int type, int dev, int mode) {
    int parent;
    char leaf[FS_NAME_MAX + 1];
    int r = split_path(cwd, path, &parent, leaf);
    if (r < 0) return r;
    if (child_of(parent, leaf) >= 0) return -EEXIST;
    for (int i = 1; i < FS_MAX; i++) {
        if (N[i].type != FT_FREE) continue;
        memset(&N[i], 0, sizeof N[i]);
        strcpy(N[i].name, leaf);
        N[i].type = (u8)type;
        N[i].dev = (u8)dev;
        N[i].mode = (u16)mode;
        N[i].parent = parent;
        return i;
    }
    return -ENOSPC;
}

static void free_node(int i) {
    if (N[i].data) kfree(N[i].data);
    memset(&N[i], 0, sizeof N[i]);
}

int fs_unlink(int cwd, const char *path, int want_dir) {
    int n = fs_lookup(cwd, path);
    if (n < 0) return n;
    if (n == 0) return -EINVAL;
    if (want_dir) {
        if (N[n].type != FT_DIR) return -ENOTDIR;
        if (fs_nth_child(n, 0) >= 0) return -ENOTEMPTY;
    } else if (N[n].type == FT_DIR) {
        return -EISDIR;
    }
    free_node(n);
    return 0;
}

int fs_rename(int cwd, const char *from, const char *to) {
    int src = fs_lookup(cwd, from);
    if (src < 0) return src;
    if (src == 0) return -EINVAL;
    int parent;
    char leaf[FS_NAME_MAX + 1];
    int r = split_path(cwd, to, &parent, leaf);
    if (r < 0) return r;
    for (int a = parent; ; a = N[a].parent) {           /* no moving a directory into itself */
        if (a == src) return -EINVAL;
        if (a == 0) break;
    }
    int dst = child_of(parent, leaf);
    if (dst == src) return 0;
    if (dst >= 0) {
        if (N[dst].type == FT_DIR) {
            if (N[src].type != FT_DIR) return -EISDIR;
            if (fs_nth_child(dst, 0) >= 0) return -ENOTEMPTY;
        } else if (N[src].type == FT_DIR) {
            return -ENOTDIR;
        }
        free_node(dst);
    }
    strcpy(N[src].name, leaf);
    N[src].parent = parent;
    return 0;
}

s64 fs_read(int node, u64 off, void *buf, u64 n) {
    if (off >= N[node].size) return 0;
    if (n > N[node].size - off) n = N[node].size - off;
    memcpy(buf, N[node].data + off, n);
    return (s64)n;
}

static int ensure_cap(int node, u64 need) {
    if (need <= N[node].cap) return 0;
    if (need > MAX_FILE_SIZE) return -EFBIG;
    u64 cap = N[node].cap ? N[node].cap : 64;
    while (cap < need) cap *= 2;
    u8 *d = krealloc(N[node].data, cap);
    if (!d) return -ENOMEM;
    memset(d + N[node].cap, 0, cap - N[node].cap);
    N[node].data = d;
    N[node].cap = cap;
    return 0;
}

s64 fs_write(int node, u64 off, const void *buf, u64 n) {
    if (off + n < off) return -EFBIG;
    int r = ensure_cap(node, off + n);
    if (r < 0) return r;
    memcpy(N[node].data + off, buf, n);
    if (off + n > N[node].size) N[node].size = off + n;
    return (s64)n;
}

int fs_truncate(int node, u64 size) {
    int r = ensure_cap(node, size);
    if (r < 0) return r;
    if (size < N[node].size) memset(N[node].data + size, 0, N[node].size - size);
    N[node].size = size;
    return 0;
}

int fs_nth_child(int dir, int n) {
    for (int i = 1; i < FS_MAX; i++) {
        if (N[i].type == FT_FREE || N[i].parent != dir) continue;
        if (n-- == 0) return i;
    }
    return -1;
}

void fs_path(int node, char *out, int max) {
    char tmp[FS_PATH_MAX];
    int pos = (int)sizeof tmp - 1;
    tmp[pos] = 0;
    if (node == 0) { out[0] = '/'; out[1] = 0; return; }
    while (node != 0 && pos > FS_NAME_MAX + 2) {
        int n = (int)strlen(N[node].name);
        pos -= n;
        memcpy(tmp + pos, N[node].name, (u64)n);
        tmp[--pos] = '/';
        node = N[node].parent;
    }
    u64 len = strlen(tmp + pos);
    if ((int)len >= max) len = (u64)max - 1;
    memcpy(out, tmp + pos, len);
    out[len] = 0;
}

int fs_mkdir_p(const char *path) {
    char tmp[FS_PATH_MAX];
    u64 n = strlen(path);
    if (n >= sizeof tmp) return -ENAMETOOLONG;
    strcpy(tmp, path);
    for (u64 i = 1; i <= n; i++) {
        if (tmp[i] != '/' && tmp[i] != 0) continue;
        char c = tmp[i];
        tmp[i] = 0;
        int r = fs_lookup(0, tmp);
        if (r < 0) {
            r = fs_create(0, tmp, FT_DIR, 0, 0755);
            if (r < 0) return r;
        }
        tmp[i] = c;
    }
    return 0;
}

int fs_count_used(void) {
    int used = 0;
    for (int i = 0; i < FS_MAX; i++) if (N[i].type != FT_FREE) used++;
    return used;
}

void fs_init(void) {
    memset(N, 0, sizeof N);
    N[0].type = FT_DIR; N[0].parent = 0; N[0].name[0] = '/'; N[0].mode = 0755;

    static const char *dirs[] = {
        "/bin", "/usr", "/usr/bin", "/usr/local", "/usr/local/bin",
        "/etc", "/dev", "/tmp", "/home", "/home/user"
    };
    for (u64 i = 0; i < sizeof dirs / sizeof dirs[0]; i++) fs_create(0, dirs[i], FT_DIR, 0, 0755);
    fs_nodes[fs_lookup(0, "/tmp")].mode = 01777;

    fs_create(0, "/dev/null",    FT_CHR, DEV_NULL, 0666);
    fs_create(0, "/dev/zero",    FT_CHR, DEV_ZERO, 0666);
    fs_create(0, "/dev/tty",     FT_CHR, DEV_TTY,  0666);
    fs_create(0, "/dev/console", FT_CHR, DEV_TTY,  0600);
    fs_create(0, "/dev/kmsg",    FT_CHR, DEV_KMSG, 0444);
    fs_create(0, "/dev/input",   FT_CHR, DEV_INPUT, 0666);
    fs_create(0, "/dev/fb0",     FT_CHR, DEV_FB,   0666);
    for (int i = 0; i < NPTYS; i++) {
        char n[16] = "/dev/ptmx0"; n[9] = (char)('0' + i);
        fs_create(0, n, FT_CHR, DEV_PTMX + i, 0666);
        char m[16] = "/dev/pts0";  m[8] = (char)('0' + i);
        fs_create(0, m, FT_CHR, DEV_PTS + i, 0666);
    }
}

/* ---------- initrd ----------
 * Appended to the kernel image by tools/mkinitrd.py:
 *   "PRKINIT1" u32 count u32 total_size
 *   then per entry: u8 kind('D'|'F') u8 0 u16 mode u16 pathlen u16 0 u32 datalen,
 *   path bytes, data bytes, padding to 4 bytes.
 */
/* Compressed form: "PRKINIZ1" u32 rawlen u32 complen, then an LZSS stream (flag byte, LSB first:
 * 1 = literal byte, 0 = 2-byte match: 12-bit distance 1..4095, 4-bit length-3). The raw data is a PRKINIT1 archive. */
static u8 *initrd_unpack(const u8 *c, u32 rawlen, u32 complen) {
    u8 *out = kmalloc(rawlen + 16);
    if (!out) return 0;
    u32 o = 0, i = 0;
    while (i < complen && o < rawlen) {
        u8 flags = c[i++];
        for (int b = 0; b < 8 && o < rawlen && i < complen; b++) {
            if (flags >> b & 1) out[o++] = c[i++];
            else {
                if (i + 2 > complen) return 0;
                u32 dist = c[i] | (u32)(c[i + 1] & 15) << 8, len = (c[i + 1] >> 4) + 3;
                i += 2;
                if (dist == 0 || dist > o) return 0;
                while (len-- && o < rawlen) { out[o] = out[o - dist]; o++; }
            }
        }
    }
    return o == rawlen ? out : 0;
}

void fs_load_initrd(void) {
    const u8 *p = (const u8 *)__image_end;
    u8 *tmp = 0;
    if (memcmp(p, "PRKINIZ1", 8) == 0) {
        u32 rawlen = *(const u32 *)(p + 8), complen = *(const u32 *)(p + 12);
        tmp = initrd_unpack(p + 16, rawlen, complen);
        if (!tmp) { klog("initrd: cannot unpack\n"); return; }
        p = tmp;
    }
    if (memcmp(p, "PRKINIT1", 8) != 0) { klog("initrd: not found\n"); return; }
    u32 count = *(const u32 *)(p + 8);
    p += 16;
    u64 bytes = 0;
    int files = 0;
    for (u32 i = 0; i < count; i++) {
        u8  kind = p[0];
        u16 mode = *(const u16 *)(p + 2);
        u16 plen = *(const u16 *)(p + 4);
        u32 dlen = *(const u32 *)(p + 8);
        char path[FS_PATH_MAX];
        if (plen >= sizeof path) { klog("initrd: path too long, stopping\n"); if (tmp) kfree(tmp); return; }
        memcpy(path, p + 12, plen);
        path[plen] = 0;
        const u8 *data = p + 12 + plen;
        p = (const u8 *)(((u64)(data + dlen) + 3) & ~3UL);

        if (kind == 'D') { fs_mkdir_p(path); continue; }

        char dir[FS_PATH_MAX];
        strcpy(dir, path);
        for (int k = (int)plen - 1; k > 0; k--) if (dir[k] == '/') { dir[k] = 0; break; }
        if (dir[0] && strcmp(dir, path)) fs_mkdir_p(dir);

        int n = fs_lookup(0, path);
        if (n < 0) n = fs_create(0, path, FT_FILE, 0, mode);
        if (n < 0) { klog("initrd: cannot create a file\n"); continue; }
        N[n].mode = mode;
        if (dlen && fs_write(n, 0, data, dlen) < 0) { klog("initrd: out of memory\n"); if (tmp) kfree(tmp); return; }
        bytes += dlen;
        files++;
    }
    if (tmp) kfree(tmp);
    klog("initrd: "); put_dec((u64)files); puts(" files, "); put_dec(bytes); puts(" bytes\n");
}
