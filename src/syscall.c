/* syscall.c - file descriptors, pipes and the system call table
 *
 * The system call numbers, argument registers and struct layouts follow Linux x86-64
 * (rax = number; rdi, rsi, rdx, r10, r8, r9 = arguments; result in rax, -errno on error),
 * so ordinary C libraries and programs can be ported with little effort.
 * Two protokernel-specific calls: 400 = process info (for ps), 401 = filesystem info (df).
 */
#include "kernel.h"

#define O_ACCMODE  3
#define O_WRONLY   1
#define O_RDWR     2
#define O_CREAT    0x40
#define O_EXCL     0x80
#define O_TRUNC    0x200
#define O_APPEND   0x400
#define O_NONBLOCK 0x800
#define O_DIRECTORY 0x10000
#define O_CLOEXEC  0x80000

enum { F_NODE = 1, F_PIPE_R, F_PIPE_W };
#define PIPE_SIZE 4096
struct pipe { u8 buf[PIPE_SIZE]; u32 r, w; int readers, writers; };
struct file { int refs, type, node, flags; u64 off; struct pipe *pipe; };

/* ---------- file objects and descriptors ---------- */
static struct file *file_new(int type, int node, int flags) {
    struct file *f = kzalloc(sizeof *f);
    if (!f) return 0;
    f->refs = 1; f->type = type; f->node = node; f->flags = flags;
    return f;
}

static void file_put(struct file *f) {
    if (--f->refs > 0) return;
    if (f->type == F_PIPE_R || f->type == F_PIPE_W) {
        struct pipe *p = f->pipe;
        if (f->type == F_PIPE_R) p->readers--; else p->writers--;
        wakeup(p);
        if (!p->readers && !p->writers) kfree(p);
    }
    kfree(f);
}

static int fd_alloc(struct proc *p, int from) {
    for (int i = from; i < NFD; i++) if (!p->fd[i]) return i;
    return -EMFILE;
}

static struct file *fd_get(int fd) {
    if (fd < 0 || fd >= NFD) return 0;
    return cur->fd[fd];
}

void files_init_std(struct proc *p) {
    int n = fs_lookup(0, "/dev/console");
    struct file *f = file_new(F_NODE, n, O_RDWR);
    if (!f) return;
    f->refs = 3;
    p->fd[0] = p->fd[1] = p->fd[2] = f;
}

void files_close_fd(struct proc *p, int fd) {
    if (fd < 0 || fd >= NFD || !p->fd[fd]) return;
    file_put(p->fd[fd]);
    p->fd[fd] = 0;
    p->cloexec &= ~(1u << fd);
}

void files_close_all(struct proc *p) {
    for (int i = 0; i < NFD; i++) files_close_fd(p, i);
}

void files_dup_all(struct proc *child, struct proc *parent) {
    for (int i = 0; i < NFD; i++) {
        child->fd[i] = parent->fd[i];
        if (child->fd[i]) child->fd[i]->refs++;
    }
}

/* ---------- pipes ---------- */
static s64 pipe_read(struct file *f, u8 *buf, u64 n) {
    struct pipe *p = f->pipe;
    for (;;) {
        u32 avail = p->w - p->r;
        if (avail) {
            u64 k = n < avail ? n : avail;
            for (u64 i = 0; i < k; i++) buf[i] = p->buf[(p->r + i) % PIPE_SIZE];
            p->r += (u32)k;
            wakeup(p);
            return (s64)k;
        }
        if (!p->writers) return 0;                          /* end of file */
        if (f->flags & O_NONBLOCK) return -EAGAIN;
        if (sig_interrupted()) return -EINTR;
        sleep_on(p);
    }
}

static s64 pipe_write(struct file *f, const u8 *buf, u64 n) {
    struct pipe *p = f->pipe;
    u64 done = 0;
    while (done < n) {
        if (!p->readers) { sig_send(cur, 13); return done ? (s64)done : -EPIPE; }
        u32 space = PIPE_SIZE - (p->w - p->r);
        if (space) {
            u64 k = n - done < space ? n - done : space;
            for (u64 i = 0; i < k; i++) p->buf[(p->w + i) % PIPE_SIZE] = buf[done + i];
            p->w += (u32)k;
            done += k;
            wakeup(p);
            continue;
        }
        if (f->flags & O_NONBLOCK) return done ? (s64)done : -EAGAIN;
        if (sig_interrupted()) return done ? (s64)done : -EINTR;
        sleep_on(p);
    }
    return (s64)done;
}

/* ---------- read / write ---------- */
#define IO_MAX (16UL << 20)

static s64 sys_read(int fd, u64 buf, u64 n) {
    struct file *f = fd_get(fd);
    if (!f) return -EBADF;
    if ((f->flags & O_ACCMODE) == O_WRONLY || f->type == F_PIPE_W) return -EBADF;
    if (n > IO_MAX) n = IO_MAX;
    if (!n) return 0;
    if (!uptr_ok(buf, n)) return -EFAULT;
    if (f->type == F_PIPE_R) return pipe_read(f, (u8 *)buf, n);

    struct inode *in = &fs_nodes[f->node];
    switch (in->type) {
    case FT_DIR:  return -EISDIR;
    case FT_FILE: {
        s64 r = fs_read(f->node, f->off, (void *)buf, n);
        if (r > 0) f->off += (u64)r;
        return r;
    }
    case FT_CHR:
        switch (in->dev) {
        case DEV_NULL: return 0;
        case DEV_ZERO: memset((void *)buf, 0, n); return (s64)n;
        case DEV_TTY:  return tty_read(0, (void *)buf, n);
        case DEV_INPUT: return input_read((void *)buf, n, (f->flags & O_NONBLOCK) != 0);
        case DEV_PTMX: case DEV_PTMX + 1: case DEV_PTMX + 2: case DEV_PTMX + 3:
            return pty_master_read(in->dev - DEV_PTMX, (void *)buf, n, (f->flags & O_NONBLOCK) != 0);
        case DEV_PTS: case DEV_PTS + 1: case DEV_PTS + 2: case DEV_PTS + 3:
            return tty_read(1 + in->dev - DEV_PTS, (void *)buf, n);
        case DEV_KMSG: {
            if (f->off >= kmsg_len) return 0;
            u64 k = kmsg_len - f->off;
            if (k > n) k = n;
            memcpy((void *)buf, kmsg_buf + f->off, k);
            f->off += k;
            return (s64)k;
        }
        }
    }
    return -EIO;
}

static s64 sys_write(int fd, u64 buf, u64 n) {
    struct file *f = fd_get(fd);
    if (!f) return -EBADF;
    if ((f->flags & O_ACCMODE) == 0 || f->type == F_PIPE_R) return -EBADF;
    if (n > IO_MAX) n = IO_MAX;
    if (!n) return 0;
    if (!uptr_ok(buf, n)) return -EFAULT;
    if (f->type == F_PIPE_W) return pipe_write(f, (const u8 *)buf, n);

    struct inode *in = &fs_nodes[f->node];
    switch (in->type) {
    case FT_DIR:  return -EISDIR;
    case FT_FILE: {
        if (f->flags & O_APPEND) f->off = in->size;
        s64 r = fs_write(f->node, f->off, (const void *)buf, n);
        if (r > 0) f->off += (u64)r;
        return r;
    }
    case FT_CHR:
        switch (in->dev) {
        case DEV_NULL: case DEV_ZERO: return (s64)n;
        case DEV_TTY:  return tty_write(0, (const void *)buf, n);
        case DEV_KMSG: tty_write(0, (const void *)buf, n); return (s64)n;
        case DEV_PTMX: case DEV_PTMX + 1: case DEV_PTMX + 2: case DEV_PTMX + 3:
            return pty_master_write(in->dev - DEV_PTMX, (const void *)buf, n);
        case DEV_PTS: case DEV_PTS + 1: case DEV_PTS + 2: case DEV_PTS + 3:
            return tty_write(1 + in->dev - DEV_PTS, (const void *)buf, n);
        }
    }
    return -EIO;
}

static s64 sys_lseek(int fd, s64 off, int whence) {
    struct file *f = fd_get(fd);
    if (!f) return -EBADF;
    if (f->type != F_NODE) return -ESPIPE;
    struct inode *in = &fs_nodes[f->node];
    if (in->type == FT_CHR) return 0;
    s64 base = whence == 0 ? 0 : whence == 1 ? (s64)f->off : whence == 2 ? (s64)in->size : -1;
    if (base < 0 || base + off < 0) return -EINVAL;
    f->off = (u64)(base + off);
    return (s64)f->off;
}

/* ---------- open / close / dup / pipe ---------- */
static s64 sys_open(u64 upath, int flags, int mode) {
    char path[FS_PATH_MAX];
    s64 r = strncpy_from_user(path, upath, sizeof path);
    if (r < 0) return r;
    int n = fs_lookup(cur->cwd, path);
    if (n < 0) {
        if (n != -ENOENT || !(flags & O_CREAT)) return n;
        n = fs_create(cur->cwd, path, FT_FILE, 0, mode & ~cur->umask & 07777);
        if (n < 0) return n;
    } else if ((flags & O_CREAT) && (flags & O_EXCL)) {
        return -EEXIST;
    }
    struct inode *in = &fs_nodes[n];
    if ((flags & O_DIRECTORY) && in->type != FT_DIR) return -ENOTDIR;
    if (in->type == FT_DIR && (flags & O_ACCMODE)) return -EISDIR;
    if ((flags & O_TRUNC) && in->type == FT_FILE && (flags & O_ACCMODE)) fs_truncate(n, 0);
    int fd = fd_alloc(cur, 0);
    if (fd < 0) return fd;
    struct file *f = file_new(F_NODE, n, flags & ~(O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC));
    if (!f) return -ENOMEM;
    cur->fd[fd] = f;
    if (flags & O_CLOEXEC) cur->cloexec |= 1u << fd;
    return fd;
}

static s64 sys_close(int fd) {
    if (!fd_get(fd)) return -EBADF;
    files_close_fd(cur, fd);
    return 0;
}

static s64 sys_dup2(int old, int new, int flags) {
    struct file *f = fd_get(old);
    if (!f) return -EBADF;
    if (new < 0 || new >= NFD) return -EBADF;
    if (old == new) return new;
    files_close_fd(cur, new);
    cur->fd[new] = f;
    f->refs++;
    if (flags & O_CLOEXEC) cur->cloexec |= 1u << new;
    return new;
}

static s64 sys_pipe(u64 ufds, int flags) {
    int rfd = fd_alloc(cur, 0);
    if (rfd < 0) return rfd;
    cur->fd[rfd] = (struct file *)1;                        /* reserve while looking for the second */
    int wfd = fd_alloc(cur, 0);
    cur->fd[rfd] = 0;
    if (wfd < 0) return wfd;
    struct pipe *p = kzalloc(sizeof *p);
    struct file *r = file_new(F_PIPE_R, 0, flags & O_NONBLOCK);
    struct file *w = file_new(F_PIPE_W, 0, (flags & O_NONBLOCK) | O_WRONLY);
    if (!p || !r || !w) { kfree(p); kfree(r); kfree(w); return -ENOMEM; }
    p->readers = p->writers = 1;
    r->pipe = w->pipe = p;
    cur->fd[rfd] = r; cur->fd[wfd] = w;
    if (flags & O_CLOEXEC) cur->cloexec |= (1u << rfd) | (1u << wfd);
    int fds[2] = { rfd, wfd };
    if (copy_to_user(ufds, fds, sizeof fds) < 0) {
        files_close_fd(cur, rfd); files_close_fd(cur, wfd);
        return -EFAULT;
    }
    return 0;
}

static s64 sys_fcntl(int fd, int cmd, u64 arg) {
    struct file *f = fd_get(fd);
    if (!f) return -EBADF;
    switch (cmd) {
    case 0: case 1030: {                                    /* F_DUPFD, F_DUPFD_CLOEXEC */
        if (arg >= NFD) return -EINVAL;
        int n = fd_alloc(cur, (int)arg);
        if (n < 0) return n;
        cur->fd[n] = f; f->refs++;
        if (cmd == 1030) cur->cloexec |= 1u << n;
        return n;
    }
    case 1: return (cur->cloexec >> fd) & 1;                /* F_GETFD */
    case 2:                                                 /* F_SETFD */
        if (arg & 1) cur->cloexec |= 1u << fd; else cur->cloexec &= ~(1u << fd);
        return 0;
    case 3: return f->flags;                                /* F_GETFL */
    case 4:                                                 /* F_SETFL */
        f->flags = (f->flags & ~(O_NONBLOCK | O_APPEND)) | ((int)arg & (O_NONBLOCK | O_APPEND));
        return 0;
    }
    return -EINVAL;
}

static s64 sys_ioctl(int fd, u64 req, u64 arg) {
    struct file *f = fd_get(fd);
    if (!f) return -EBADF;
    if (f->type != F_NODE || fs_nodes[f->node].type != FT_CHR) return -ENOTTY;
    int dev = fs_nodes[f->node].dev;
    if (dev == DEV_FB || dev == DEV_INPUT) return gfx_ioctl(dev, req, arg);
    if (dev >= DEV_PTMX && dev < DEV_PTMX + NPTYS) return pty_ioctl(dev - DEV_PTMX, req, arg);
    if (dev >= DEV_PTS && dev < DEV_PTS + NPTYS) return tty_ioctl(1 + dev - DEV_PTS, req, arg);
    if (dev != DEV_TTY) return -ENOTTY;
    return tty_ioctl(0, req, arg);
}

/* ---------- stat / directories ---------- */
static void fill_stat(u8 *st, int node, int is_pipe) {
    memset(st, 0, 144);
    u32 mode, size = 0;
    u64 rdev = 0;
    u32 nlink = 1;
    if (is_pipe) {
        mode = 0010000 | 0600;
    } else {
        struct inode *in = &fs_nodes[node];
        mode = in->mode & 07777;
        if (in->type == FT_DIR) { mode |= 0040000; nlink = 2; }
        else if (in->type == FT_CHR) { mode |= 0020000; rdev = in->dev; }
        else { mode |= 0100000; size = (u32)in->size; }
    }
    *(u64 *)(st + 0)  = 1;
    *(u64 *)(st + 8)  = (u64)node + 1;
    *(u64 *)(st + 16) = nlink;
    *(u32 *)(st + 24) = mode;
    *(u64 *)(st + 40) = rdev;
    *(s64 *)(st + 48) = size;
    *(s64 *)(st + 56) = 4096;
    *(s64 *)(st + 64) = (size + 511) / 512;
}

static s64 sys_stat(u64 upath, u64 ust) {
    char path[FS_PATH_MAX];
    s64 r = strncpy_from_user(path, upath, sizeof path);
    if (r < 0) return r;
    int n = fs_lookup(cur->cwd, path);
    if (n < 0) return n;
    u8 st[144];
    fill_stat(st, n, 0);
    return copy_to_user(ust, st, sizeof st);
}

static s64 sys_fstat(int fd, u64 ust) {
    struct file *f = fd_get(fd);
    if (!f) return -EBADF;
    u8 st[144];
    fill_stat(st, f->node, f->type != F_NODE);
    return copy_to_user(ust, st, sizeof st);
}

static s64 sys_getdents64(int fd, u64 buf, u64 count) {
    struct file *f = fd_get(fd);
    if (!f) return -EBADF;
    if (f->type != F_NODE || fs_nodes[f->node].type != FT_DIR) return -ENOTDIR;
    if (!uptr_ok(buf, count)) return -EFAULT;
    u64 pos = 0;
    for (;;) {
        const char *name;
        int ino, type;
        if (f->off == 0)      { name = ".";  ino = f->node;                  type = 4; }
        else if (f->off == 1) { name = ".."; ino = fs_nodes[f->node].parent; type = 4; }
        else {
            int c = fs_nth_child(f->node, (int)f->off - 2);
            if (c < 0) break;
            name = fs_nodes[c].name; ino = c;
            type = fs_nodes[c].type == FT_DIR ? 4 : fs_nodes[c].type == FT_CHR ? 2 : 8;
        }
        u64 nl = strlen(name);
        u64 reclen = (19 + nl + 1 + 7) & ~7UL;
        if (pos + reclen > count) { if (!pos) return -EINVAL; break; }
        u8 *d = (u8 *)buf + pos;
        *(u64 *)(d + 0)  = (u64)ino + 1;
        *(s64 *)(d + 8)  = (s64)f->off + 1;
        *(u16 *)(d + 16) = (u16)reclen;
        d[18] = (u8)type;
        memcpy(d + 19, name, nl + 1);
        pos += reclen;
        f->off++;
    }
    return (s64)pos;
}

static s64 sys_path_op(int op, u64 u1, u64 u2, int mode) {
    char a[FS_PATH_MAX], b[FS_PATH_MAX];
    s64 r = strncpy_from_user(a, u1, sizeof a);
    if (r < 0) return r;
    switch (op) {
    case 0: {                                               /* mkdir */
        int n = fs_create(cur->cwd, a, FT_DIR, 0, mode & ~cur->umask & 0777);
        return n < 0 ? n : 0;
    }
    case 1: return fs_unlink(cur->cwd, a, 1);               /* rmdir */
    case 2: return fs_unlink(cur->cwd, a, 0);               /* unlink */
    case 3:                                                 /* rename */
        r = strncpy_from_user(b, u2, sizeof b);
        if (r < 0) return r;
        return fs_rename(cur->cwd, a, b);
    case 4: {                                               /* chdir */
        int n = fs_lookup(cur->cwd, a);
        if (n < 0) return n;
        if (fs_nodes[n].type != FT_DIR) return -ENOTDIR;
        cur->cwd = n;
        return 0;
    }
    case 5: {                                               /* chmod */
        int n = fs_lookup(cur->cwd, a);
        if (n < 0) return n;
        fs_nodes[n].mode = (u16)(mode & 07777);
        return 0;
    }
    case 6: {                                               /* access / existence */
        int n = fs_lookup(cur->cwd, a);
        return n < 0 ? n : 0;
    }
    case 7: {                                               /* truncate */
        int n = fs_lookup(cur->cwd, a);
        if (n < 0) return n;
        if (fs_nodes[n].type != FT_FILE) return -EISDIR;
        return fs_truncate(n, (u64)mode);
    }
    }
    return -ENOSYS;
}

static s64 sys_getcwd(u64 buf, u64 size) {
    char p[FS_PATH_MAX];
    fs_path(cur->cwd, p, sizeof p);
    u64 n = strlen(p) + 1;
    if (n > size) return -ERANGE;
    if (copy_to_user(buf, p, n) < 0) return -EFAULT;
    return (s64)n;
}

/* ---------- time ---------- */
static u8 cmos(u8 r) { outb(0x70, r); return inb(0x71); }
static u8 bcd(u8 v) { return (u8)((v & 15) + (v >> 4) * 10); }

static s64 days_from_civil(s64 y, int m, int d) {
    y -= m <= 2;
    s64 era = y / 400;
    s64 yoe = y - era * 400;
    s64 doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    s64 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static u64 boot_epoch;                                      /* seconds since 1970 at boot */

static void rtc_read(void) {
    while (cmos(0x0A) & 0x80) { }
    u8 sec = cmos(0), min = cmos(2), hr = cmos(4), day = cmos(7), mon = cmos(8), yr = cmos(9);
    u8 b = cmos(0x0B);
    int pm = hr & 0x80;
    hr &= 0x7F;
    if (!(b & 4)) { sec = bcd(sec); min = bcd(min); hr = bcd(hr); day = bcd(day); mon = bcd(mon); yr = bcd(yr); }
    if (!(b & 2)) { hr = (u8)(hr % 12); if (pm) hr += 12; }
    s64 days = days_from_civil(2000 + yr, mon, day);
    boot_epoch = (u64)(days * 86400 + hr * 3600 + min * 60 + sec) - ticks / HZ;
}

static s64 sys_clock_gettime(int clk, u64 uts) {
    s64 ts[2];
    u64 t = ticks;
    ts[0] = (s64)(t / HZ) + (clk == 0 ? (s64)boot_epoch : 0);
    ts[1] = (s64)(t % HZ) * (1000000000 / HZ);
    return copy_to_user(uts, ts, sizeof ts);
}

static s64 sys_nanosleep(u64 ureq, u64 urem) {
    s64 req[2];
    if (copy_from_user(req, ureq, sizeof req) < 0) return -EFAULT;
    if (req[0] < 0 || req[1] < 0 || req[1] >= 1000000000) return -EINVAL;
    u64 t = (u64)req[0] * HZ + ((u64)req[1] + (1000000000 / HZ - 1)) / (1000000000 / HZ);
    u64 end = ticks + t;
    if (!t) { yield(); return 0; }
    while (ticks < end) {
        if (sig_interrupted()) {
            if (urem) {
                u64 left = end - ticks;
                s64 rem[2] = { (s64)(left / HZ), (s64)(left % HZ) * (1000000000 / HZ) };
                copy_to_user(urem, rem, sizeof rem);
            }
            return -EINTR;
        }
        cur->wake_tick = end;
        sleep_on(&cur->wake_tick);
    }
    return 0;
}

/* ---------- system information ---------- */
static s64 sys_uname(u64 ubuf) {
    char u[6][65];
    memset(u, 0, sizeof u);
    strcpy(u[0], "protokernel");
    strcpy(u[1], "protokernel");
    strcpy(u[2], KVERSION);
    strcpy(u[3], "#1 protokernel");
    strcpy(u[4], "x86_64");
    strcpy(u[5], "(none)");
    return copy_to_user(ubuf, u, sizeof u);
}

static int count_procs(void) {
    int n = 0;
    for (int i = 0; i < NPROC; i++) if (procs[i].state != P_UNUSED) n++;
    return n;
}

static s64 sys_sysinfo(u64 ubuf) {
    u8 si[112];
    memset(si, 0, sizeof si);
    *(s64 *)(si + 0)  = (s64)(ticks / HZ);
    *(u64 *)(si + 32) = pmm_total_pages() * PAGE_SIZE;
    *(u64 *)(si + 40) = pmm_free_pages() * PAGE_SIZE;
    *(u16 *)(si + 80) = (u16)count_procs();
    *(u32 *)(si + 104) = 1;
    return copy_to_user(ubuf, si, sizeof si);
}

struct pinfo { s32 pid, ppid, pgid, state; char name[24]; };
struct finfo { u64 nodes_used, nodes_max, bytes_used, mem_total, mem_free, uptime_ticks; };

static s64 sys_procinfo(u64 index, u64 uout) {
    if (index >= NPROC) return -EINVAL;
    struct proc *p = &procs[index];
    if (p->state == P_UNUSED) return 0;
    struct pinfo pi;
    memset(&pi, 0, sizeof pi);
    pi.pid = p->pid; pi.ppid = p->ppid; pi.pgid = p->pgid; pi.state = p->state;
    memcpy(pi.name, p->name, sizeof pi.name);
    if (copy_to_user(uout, &pi, sizeof pi) < 0) return -EFAULT;
    return 1;
}

static s64 sys_fsinfo(u64 uout) {
    struct finfo fi;
    fi.nodes_used = (u64)fs_count_used();
    fi.nodes_max = FS_MAX;
    fi.bytes_used = 0;
    for (int i = 0; i < FS_MAX; i++) if (fs_nodes[i].type == FT_FILE) fi.bytes_used += fs_nodes[i].size;
    fi.mem_total = pmm_total_pages() * PAGE_SIZE;
    fi.mem_free = pmm_free_pages() * PAGE_SIZE;
    fi.uptime_ticks = ticks;
    return copy_to_user(uout, &fi, sizeof fi);
}

static s64 sys_reboot(u64 magic, u64 cmd) {
    if (magic != 0xFEE1DEAD) return -EINVAL;
    if (cmd == 0x01234567) {                                /* restart */
        puts("Restarting...\n");
        outb(0x64, 0xFE);
        for (;;) __asm__ volatile("cli; hlt");
    }
    if (cmd == 0x4321FEDC || cmd == 0xCDEF0123) {           /* power off / halt */
        puts("\nSystem halted.\n");
        if (cmd == 0x4321FEDC) {
            outw(0x604, 0x2000);                            /* QEMU */
            outw(0xB004, 0x2000);                           /* Bochs, old QEMU */
            outw(0x4004, 0x3400);                           /* VirtualBox */
            puts("(power off is not supported here; it is safe to switch off)\n");
        }
        for (;;) __asm__ volatile("cli; hlt");
    }
    return -EINVAL;
}

/* ---------- signals and process groups ---------- */
static s64 sys_sigaction(int sig, u64 uact, u64 uold) {
    if (sig < 1 || sig > 31 || sig == 9) return -EINVAL;
    struct sigaction_k *a = &cur->sigact[sig];
    if (uold && copy_to_user(uold, a, sizeof *a) < 0) return -EFAULT;
    if (uact) {
        struct sigaction_k n;
        if (copy_from_user(&n, uact, sizeof n) < 0) return -EFAULT;
        if (n.handler > 1 && !(n.flags & 0x04000000UL)) return -EINVAL;   /* SA_RESTORER required */
        *a = n;
        if (n.handler == 1) cur->sig_pending &= ~(1u << sig);
    }
    return 0;
}

static s64 sys_sigprocmask(int how, u64 uset, u64 uold) {
    u64 old = cur->sig_mask;
    if (uold && copy_to_user(uold, &old, 8) < 0) return -EFAULT;
    if (uset) {
        u64 set;
        if (copy_from_user(&set, uset, 8) < 0) return -EFAULT;
        u32 s = (u32)set & ~(1u << 9);
        if (how == 0) cur->sig_mask |= s;
        else if (how == 1) cur->sig_mask &= ~s;
        else if (how == 2) cur->sig_mask = s;
        else return -EINVAL;
    }
    return 0;
}

static s64 sys_kill(int pid, int sig) {
    if (sig < 0 || sig > 31) return -EINVAL;
    int found = 0;
    for (int i = 0; i < NPROC; i++) {
        struct proc *p = &procs[i];
        if (p->state == P_UNUSED) continue;
        int match = pid > 0 ? p->pid == pid
                  : pid == 0 ? p->pgid == cur->pgid
                  : pid == -1 ? p->pid != 1 && p != cur
                  : p->pgid == -pid;
        if (!match) continue;
        found = 1;
        if (sig) sig_send(p, sig);
    }
    return found ? 0 : -ESRCH;
}

static s64 sys_setpgid(int pid, int pgid) {
    struct proc *p = pid == 0 ? cur : 0;
    if (!p) for (int i = 0; i < NPROC; i++) if (procs[i].state != P_UNUSED && procs[i].pid == pid) p = &procs[i];
    if (!p) return -ESRCH;
    if (p != cur && p->ppid != cur->pid) return -EPERM;
    p->pgid = pgid ? pgid : p->pid;
    return 0;
}

static s64 sys_getpgid(int pid) {
    if (pid == 0) return cur->pgid;
    for (int i = 0; i < NPROC; i++) if (procs[i].state != P_UNUSED && procs[i].pid == pid) return procs[i].pgid;
    return -ESRCH;
}

/* ---------- the table ---------- */
s64 syscall_dispatch(struct trapframe *tf) {
    u64 nr = tf->rax, a0 = tf->rdi, a1 = tf->rsi, a2 = tf->rdx, a3 = tf->r10;
    cur->sysnr = nr;

    switch (nr) {
    case 0:   return sys_read((int)a0, a1, a2);
    case 1:   return sys_write((int)a0, a1, a2);
    case 2:   return sys_open(a0, (int)a1, (int)a2);
    case 3:   return sys_close((int)a0);
    case 4: case 6: return sys_stat(a0, a1);                /* stat, lstat (no symlinks) */
    case 5:   return sys_fstat((int)a0, a1);
    case 8:   return sys_lseek((int)a0, (s64)a1, (int)a2);
    case 12:  return do_brk(a0);
    case 13:  return sys_sigaction((int)a0, a1, a2);
    case 14:  return sys_sigprocmask((int)a0, a1, a2);
    case 15:  return do_sigreturn(tf);
    case 16:  return sys_ioctl((int)a0, a1, a2);
    case 21:  return sys_path_op(6, a0, 0, 0);              /* access */
    case 22:  return sys_pipe(a0, 0);
    case 24:  yield(); return 0;
    case 32:  { int n = fd_get((int)a0) ? fd_alloc(cur, 0) : -EBADF; if (n < 0) return n; return sys_dup2((int)a0, n, 0); }
    case 33:  return sys_dup2((int)a0, (int)a1, 0);
    case 34:  while (!sig_interrupted()) sleep_on(&cur->sysnr); return -EINTR;   /* pause */
    case 35:  return sys_nanosleep(a0, a1);
    case 39:  return cur->pid;
    case 57: case 58: return do_fork(tf);                   /* fork, vfork */
    case 59: {                                              /* execve */
        char path[FS_PATH_MAX];
        s64 r = strncpy_from_user(path, a0, sizeof path);
        if (r < 0) return r;
        return do_execve(tf, path, a1, a2);
    }
    case 60: case 231: do_exit((int)a0);                    /* exit, exit_group */
    case 61:  return do_wait4((int)a0, a1, (int)a2);
    case 62:  return sys_kill((int)a0, (int)a1);
    case 63:  return sys_uname(a0);
    case 72:  return sys_fcntl((int)a0, (int)a1, a2);
    case 76:  return sys_path_op(7, a0, 0, (int)a1);        /* truncate */
    case 77:  {                                             /* ftruncate */
        struct file *f = fd_get((int)a0);
        if (!f) return -EBADF;
        if (f->type != F_NODE || fs_nodes[f->node].type != FT_FILE) return -EINVAL;
        return fs_truncate(f->node, a1);
    }
    case 79:  return sys_getcwd(a0, a1);
    case 80:  return sys_path_op(4, a0, 0, 0);              /* chdir */
    case 82:  return sys_path_op(3, a0, a1, 0);             /* rename */
    case 83:  return sys_path_op(0, a0, 0, (int)a1);        /* mkdir */
    case 84:  return sys_path_op(1, a0, 0, 0);              /* rmdir */
    case 87:  return sys_path_op(2, a0, 0, 0);              /* unlink */
    case 89:  return -EINVAL;                               /* readlink: no symlinks */
    case 90:  return sys_path_op(5, a0, 0, (int)a1);        /* chmod */
    case 95:  { int old = cur->umask; cur->umask = (int)a0 & 0777; return old; }
    case 96:  {                                             /* gettimeofday */
        s64 tv[2] = { (s64)(boot_epoch + ticks / HZ), (s64)(ticks % HZ) * (1000000 / HZ) };
        return a0 ? copy_to_user(a0, tv, sizeof tv) : 0;
    }
    case 99:  return sys_sysinfo(a0);
    case 102: case 104: case 107: case 108: return 0;       /* getuid/gid/euid/egid: everything is root */
    case 109: return sys_setpgid((int)a0, (int)a1);
    case 110: return cur->ppid;
    case 111: return cur->pgid;
    case 112: cur->pgid = cur->pid; tty_console_setsid(cur->pid); return cur->pid;      /* setsid */
    case 121: return sys_getpgid((int)a0);
    case 162: return 0;                                     /* sync: everything lives in RAM */
    case 169: return sys_reboot(a0, a2);
    case 201: { s64 t = (s64)(boot_epoch + ticks / HZ); if (a0 && copy_to_user(a0, &t, 8) < 0) return -EFAULT; return t; }
    case 217: return sys_getdents64((int)a0, a1, a2);
    case 228: return sys_clock_gettime((int)a0, a1);
    case 292: return sys_dup2((int)a0, (int)a1, (int)a2);   /* dup3 */
    case 293: return sys_pipe(a0, (int)a1);                 /* pipe2 */
    case 400: return sys_procinfo(a0, a1);
    case 401: return sys_fsinfo(a0);
    case 402: return usb_info(a0, a1);
    case 403: return net_info(a0);
    case 404: return net_config(a0, a1, a2);
    case 405: return net_ping(a0, a1);
    }
    (void)a3;
    kmsg_enabled = 1;
    puts("[pid "); put_dec((u64)cur->pid); puts("] unimplemented system call "); put_dec(nr); puts("\n");
    kmsg_enabled = 0;
    return -ENOSYS;
}

void syscall_init(void) { rtc_read(); }
