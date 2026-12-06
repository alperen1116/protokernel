/* libc.c - the small C library of protokernel user space.
 * Just enough of POSIX for Neutron Shell and the Core Utils: stdio, string, stdlib,
 * unistd, signals, directories, glob, passwd.  Static, no threads, no locale. */
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <glob.h>
#include <pwd.h>
#include <dirent.h>
#include <termios.h>
#include <time.h>
#include <ctype.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/wait.h>

/* ------------------------------------------------------------------ */
/* system calls                                                        */
/* ------------------------------------------------------------------ */
int errno;
int *__errno_location(void) { return &errno; }

static long sc(long n, long a, long b, long c, long d) {
    long r;
    register long r10 __asm__("r10") = d;
    __asm__ volatile("syscall" : "=a"(r) : "0"(n), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
    if (r < 0 && r > -4096) { errno = (int)-r; return -1; }
    return r;
}
long syscall(long n, long a, long b, long c, long d) { return sc(n, a, b, c, d); }
#define S0(n)          sc(n, 0, 0, 0, 0)
#define S1(n, a)       sc(n, (long)(a), 0, 0, 0)
#define S2(n, a, b)    sc(n, (long)(a), (long)(b), 0, 0)
#define S3(n, a, b, c) sc(n, (long)(a), (long)(b), (long)(c), 0)

ssize_t read(int fd, void *b, size_t n)        { return S3(0, fd, b, n); }
ssize_t write(int fd, const void *b, size_t n) { return S3(1, fd, b, n); }
int open(const char *p, int fl, ...) {
    va_list ap; va_start(ap, fl);
    int mode = (fl & O_CREAT) ? va_arg(ap, int) : 0;
    va_end(ap);
    return (int)S3(2, p, fl, mode);
}
int close(int fd)                          { return (int)S1(3, fd); }
int stat(const char *p, struct stat *s)    { return (int)S2(4, p, s); }
int fstat(int fd, struct stat *s)          { return (int)S2(5, fd, s); }
int lstat(const char *p, struct stat *s)   { return (int)S2(6, p, s); }
off_t lseek(int fd, off_t o, int w)        { return S3(8, fd, o, w); }
int ioctl(int fd, unsigned long rq, ...) {
    va_list ap; va_start(ap, rq);
    long arg = va_arg(ap, long);
    va_end(ap);
    return (int)S3(16, fd, rq, arg);
}
int access(const char *p, int m)           { return (int)S2(21, p, m); }
int pipe(int f[2])                         { return (int)S1(22, f); }
int dup(int fd)                            { return (int)S1(32, fd); }
int dup2(int a, int b)                     { return (int)S2(33, a, b); }
int nanosleep(const struct timespec *a, struct timespec *b) { return (int)S2(35, a, b); }
pid_t getpid(void)                         { return (pid_t)S0(39); }
pid_t fork(void)                           { return (pid_t)S0(57); }
int execve(const char *p, char *const a[], char *const e[]) { return (int)S3(59, p, a, e); }
void _exit(int c)                          { S1(60, c); for (;;); }
pid_t waitpid(pid_t p, int *st, int o)     { return (pid_t)sc(61, p, (long)st, o, 0); }
pid_t wait(int *st)                        { return waitpid(-1, st, 0); }
int kill(pid_t p, int s)                   { return (int)S2(62, p, s); }
int fcntl(int fd, int cmd, ...) {
    va_list ap; va_start(ap, cmd);
    long arg = va_arg(ap, long);
    va_end(ap);
    return (int)S3(72, fd, cmd, arg);
}
int truncate(const char *p, off_t n)       { return (int)S2(76, p, n); }
int ftruncate(int fd, off_t n)             { return (int)S2(77, fd, n); }
char *getcwd(char *b, size_t n)            { return S2(79, b, n) < 0 ? NULL : b; }
int chdir(const char *p)                   { return (int)S1(80, p); }
int rename(const char *a, const char *b)   { return (int)S2(82, a, b); }
int mkdir(const char *p, mode_t m)         { return (int)S2(83, p, m); }
int rmdir(const char *p)                   { return (int)S1(84, p); }
int unlink(const char *p)                  { return (int)S1(87, p); }
int remove(const char *p)                  { return unlink(p) == 0 ? 0 : rmdir(p); }
int chmod(const char *p, mode_t m)         { return (int)S2(90, p, m); }
mode_t umask(mode_t m)                     { return (mode_t)S1(95, m); }
uid_t getuid(void)                         { return 0; }
uid_t geteuid(void)                        { return 0; }
gid_t getgid(void)                         { return 0; }
pid_t getppid(void)                        { return (pid_t)S0(110); }
pid_t getpgrp(void)                        { return (pid_t)S0(111); }
int setpgid(pid_t p, pid_t g)              { return (int)S2(109, p, g); }
pid_t setsid(void)                         { return (pid_t)S0(112); }
void sync(void)                            { S0(162); }
time_t time(time_t *t) { long r = S1(201, 0); if (t) *t = r; return r; }
int getdents64(int fd, void *b, size_t n)  { return (int)S3(217, fd, b, n); }
int tcgetattr(int fd, struct termios *t)   { return (int)S3(16, fd, 0x5401, t); }
int tcsetattr(int fd, int o, const struct termios *t) { return (int)S3(16, fd, 0x5402 + o, t); }
int tcsetpgrp(int fd, pid_t p)             { return (int)S3(16, fd, 0x5410, &p); }
pid_t tcgetpgrp(int fd)                    { pid_t p; return S3(16, fd, 0x540F, &p) < 0 ? -1 : p; }
int isatty(int fd)                         { struct termios t; return tcgetattr(fd, &t) == 0; }

int gethostname(char *b, size_t n) {
    char u[6][65];
    if (S1(63, u) < 0) return -1;
    strncpy(b, u[1], n);
    if (n) b[n - 1] = 0;
    return 0;
}
unsigned sleep(unsigned s) { struct timespec t = { s, 0 }; nanosleep(&t, NULL); return 0; }
int usleep(unsigned us) { struct timespec t = { us / 1000000, (long)(us % 1000000) * 1000 }; return nanosleep(&t, NULL); }

/* ------------------------------------------------------------------ */
/* signals                                                             */
/* ------------------------------------------------------------------ */
struct ksigaction { void *handler; unsigned long flags; void *restorer; unsigned long mask; };
extern void __restore_rt(void);
__asm__(".text\n.globl __restore_rt\n__restore_rt:\n mov $15, %eax\n syscall\n");

sighandler_t signal(int sig, sighandler_t h) {
    struct ksigaction a = { (void *)h, 0x04000000UL /* SA_RESTORER */, (void *)__restore_rt, 0 }, old;
    if (sc(13, sig, (long)&a, (long)&old, 8) < 0) return SIG_ERR;
    return (sighandler_t)old.handler;
}
int raise(int s) { return kill(getpid(), s); }

/* ------------------------------------------------------------------ */
/* string                                                              */
/* ------------------------------------------------------------------ */
void *memcpy(void *d, const void *s, size_t n) {
    void *r = d;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}
void *memmove(void *d, const void *s, size_t n) {
    unsigned char *a = d; const unsigned char *b = s;
    if (a < b) { while (n--) *a++ = *b++; }
    else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
void *memset(void *d, int c, size_t n) {
    void *r = d;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return r;
}
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++) if (*x != *y) return *x - *y;
    return 0;
}
void *memchr(const void *s, int c, size_t n) {
    const unsigned char *p = s;
    for (; n; n--, p++) if (*p == (unsigned char)c) return (void *)p;
    return NULL;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
size_t strnlen(const char *s, size_t m) { size_t n = 0; while (n < m && s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
int strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) { if (*a != *b) return (unsigned char)*a - (unsigned char)*b; if (!*a) return 0; }
    return 0;
}
int strcasecmp(const char *a, const char *b) {
    while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { a++; b++; }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)); return r; }
char *strncpy(char *d, const char *s, size_t n) {
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
char *strncat(char *d, const char *s, size_t n) {
    char *e = d + strlen(d);
    while (n-- && *s) *e++ = *s++;
    *e = 0;
    return d;
}
char *strchr(const char *s, int c) {
    for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return NULL; }
}
char *strrchr(const char *s, int c) {
    const char *r = NULL;
    for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; }
}
char *strstr(const char *h, const char *n) {
    size_t l = strlen(n);
    if (!l) return (char *)h;
    for (; *h; h++) if (!strncmp(h, n, l)) return (char *)h;
    return NULL;
}
char *strdup(const char *s) { size_t n = strlen(s) + 1; char *p = malloc(n); if (p) memcpy(p, s, n); return p; }
char *strndup(const char *s, size_t m) {
    size_t n = strnlen(s, m);
    char *p = malloc(n + 1);
    if (p) { memcpy(p, s, n); p[n] = 0; }
    return p;
}
size_t strspn(const char *s, const char *a) { size_t n = 0; while (s[n] && strchr(a, s[n])) n++; return n; }
size_t strcspn(const char *s, const char *r) { size_t n = 0; while (s[n] && !strchr(r, s[n])) n++; return n; }
char *strpbrk(const char *s, const char *a) { s += strcspn(s, a); return *s ? (char *)s : NULL; }
char *strtok(char *s, const char *d) {
    static char *save;
    if (!s) s = save;
    if (!s) return NULL;
    s += strspn(s, d);
    if (!*s) { save = NULL; return NULL; }
    char *e = s + strcspn(s, d);
    if (*e) { *e = 0; save = e + 1; } else save = NULL;
    return s;
}
char *strerror(int e) {
    switch (e) {
    case 0: return "Success";
    case EPERM: return "Operation not permitted";
    case ENOENT: return "No such file or directory";
    case ESRCH: return "No such process";
    case EINTR: return "Interrupted system call";
    case EIO: return "Input/output error";
    case E2BIG: return "Argument list too long";
    case ENOEXEC: return "Exec format error";
    case EBADF: return "Bad file descriptor";
    case ECHILD: return "No child processes";
    case EAGAIN: return "Resource temporarily unavailable";
    case ENOMEM: return "Cannot allocate memory";
    case EACCES: return "Permission denied";
    case EFAULT: return "Bad address";
    case EEXIST: return "File exists";
    case ENOTDIR: return "Not a directory";
    case EISDIR: return "Is a directory";
    case EINVAL: return "Invalid argument";
    case EMFILE: return "Too many open files";
    case ENOTTY: return "Inappropriate ioctl for device";
    case EFBIG: return "File too large";
    case ENOSPC: return "No space left on device";
    case ESPIPE: return "Illegal seek";
    case EPIPE: return "Broken pipe";
    case ERANGE: return "Numerical result out of range";
    case ENAMETOOLONG: return "File name too long";
    case ENOSYS: return "Function not implemented";
    case ENOTEMPTY: return "Directory not empty";
    }
    return "Unknown error";
}
char *strsignal(int s) {
    switch (s) {
    case SIGHUP: return "Hangup";
    case SIGINT: return "Interrupt";
    case SIGQUIT: return "Quit";
    case SIGILL: return "Illegal instruction";
    case SIGABRT: return "Aborted";
    case SIGFPE: return "Floating point exception";
    case SIGKILL: return "Killed";
    case SIGSEGV: return "Segmentation fault";
    case SIGPIPE: return "Broken pipe";
    case SIGALRM: return "Alarm clock";
    case SIGTERM: return "Terminated";
    case SIGUSR1: return "User defined signal 1";
    case SIGUSR2: return "User defined signal 2";
    }
    return "Unknown signal";
}

/* ------------------------------------------------------------------ */
/* malloc: brk-based first-fit with coalescing                         */
/* ------------------------------------------------------------------ */
struct blk { size_t size; int free; struct blk *next, *prev; };   /* 32-byte header */
static struct blk *heap_head, *heap_tail;

static void *do_brk(void *a) { return (void *)S1(12, a); }

void *malloc(size_t n) {
    if (!n) n = 1;
    n = (n + 15) & ~15UL;
    for (struct blk *b = heap_head; b; b = b->next) {
        if (!b->free || b->size < n) continue;
        if (b->size >= n + sizeof(struct blk) + 16) {          /* split */
            struct blk *r = (struct blk *)((char *)(b + 1) + n);
            r->size = b->size - n - sizeof *b; r->free = 1; r->next = b->next; r->prev = b;
            if (b->next) b->next->prev = r; else heap_tail = r;
            b->next = r; b->size = n;
        }
        b->free = 0;
        return b + 1;
    }
    char *cur = do_brk(0);
    if ((long)cur == -1) { errno = ENOMEM; return NULL; }
    size_t need = n + sizeof(struct blk);
    char *want = cur + ((need + 4095) & ~4095UL);
    if (do_brk(want) != want) { errno = ENOMEM; return NULL; }
    struct blk *b = (struct blk *)cur;
    b->size = (size_t)(want - cur) - sizeof *b; b->free = 0; b->next = NULL; b->prev = heap_tail;
    if (heap_tail) heap_tail->next = b; else heap_head = b;
    heap_tail = b;
    if (b->size >= n + sizeof(struct blk) + 16) {
        struct blk *r = (struct blk *)((char *)(b + 1) + n);
        r->size = b->size - n - sizeof *b; r->free = 1; r->next = NULL; r->prev = b;
        b->next = r; b->size = n; heap_tail = r;
    }
    return b + 1;
}
void free(void *p) {
    if (!p) return;
    struct blk *b = (struct blk *)p - 1;
    b->free = 1;
    if (b->next && b->next->free) {
        b->size += sizeof *b + b->next->size; b->next = b->next->next;
        if (b->next) b->next->prev = b; else heap_tail = b;
    }
    if (b->prev && b->prev->free) {
        struct blk *q = b->prev;
        q->size += sizeof *b + b->size; q->next = b->next;
        if (b->next) b->next->prev = q; else heap_tail = q;
    }
}
void *calloc(size_t a, size_t b) { void *p = malloc(a * b); if (p) memset(p, 0, a * b); return p; }
void *realloc(void *p, size_t n) {
    if (!p) return malloc(n);
    struct blk *b = (struct blk *)p - 1;
    if (b->size >= n) return p;
    void *q = malloc(n);
    if (!q) return NULL;
    memcpy(q, p, b->size);
    free(p);
    return q;
}

/* ------------------------------------------------------------------ */
/* stdlib                                                              */
/* ------------------------------------------------------------------ */
char **environ;
static int env_owned;                       /* environ array was copied to the heap */

static int env_find(const char *name, size_t n) {
    if (!environ) return -1;
    for (int i = 0; environ[i]; i++)
        if (!strncmp(environ[i], name, n) && environ[i][n] == '=') return i;
    return -1;
}
char *getenv(const char *name) {
    int i = env_find(name, strlen(name));
    return i < 0 ? NULL : environ[i] + strlen(name) + 1;
}
static int env_copy(void) {
    if (env_owned) return 0;
    int n = 0;
    while (environ && environ[n]) n++;
    char **e = malloc((size_t)(n + 2) * sizeof *e);
    if (!e) return -1;
    for (int i = 0; i < n; i++) e[i] = environ[i];
    e[n] = NULL;
    environ = e; env_owned = 1;
    return 0;
}
int setenv(const char *name, const char *val, int overwrite) {
    if (!name || !*name || strchr(name, '=')) { errno = EINVAL; return -1; }
    if (env_copy() < 0) return -1;
    size_t nl = strlen(name);
    int i = env_find(name, nl);
    if (i >= 0 && !overwrite) return 0;
    char *s = malloc(nl + strlen(val) + 2);
    if (!s) return -1;
    memcpy(s, name, nl); s[nl] = '='; strcpy(s + nl + 1, val);
    if (i >= 0) { environ[i] = s; return 0; }
    int n = 0;
    while (environ[n]) n++;
    char **e = realloc(environ, (size_t)(n + 2) * sizeof *e);
    if (!e) return -1;
    environ = e; environ[n] = s; environ[n + 1] = NULL;
    return 0;
}
int unsetenv(const char *name) {
    if (env_copy() < 0) return -1;
    int i = env_find(name, strlen(name));
    if (i < 0) return 0;
    for (; environ[i]; i++) environ[i] = environ[i + 1];
    return 0;
}
unsigned long strtoul(const char *s, char **end, int base) {
    while (isspace((unsigned char)*s)) s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { s += 2; base = 16; }
    else if (base == 0 && s[0] == '0') base = 8;
    else if (base == 0) base = 10;
    unsigned long v = 0;
    const char *st = s;
    for (;; s++) {
        int d;
        if (isdigit((unsigned char)*s)) d = *s - '0';
        else if (isalpha((unsigned char)*s)) d = tolower((unsigned char)*s) - 'a' + 10;
        else break;
        if (d >= base) break;
        v = v * (unsigned)base + (unsigned)d;
    }
    if (end) *end = (char *)(s == st ? (st - 0) : s);
    return neg ? -v : v;
}
long strtol(const char *s, char **end, int base) {
    while (isspace((unsigned char)*s)) s++;
    int neg = (*s == '-');
    const char *q = s;
    if (*q == '-' || *q == '+') q++;
    unsigned long v = strtoul(q, end, base);
    if (end && *end == q) *end = (char *)s;
    return neg ? -(long)v : (long)v;
}
int atoi(const char *s) { return (int)strtol(s, NULL, 10); }
long atol(const char *s) { return strtol(s, NULL, 10); }
int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }

void qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *)) {
    char *a = base, tmp[64];
    if (sz > sizeof tmp) return;
    for (size_t i = 1; i < n; i++) {                 /* insertion sort: tiny, stable */
        memcpy(tmp, a + i * sz, sz);
        size_t j = i;
        while (j > 0 && cmp(a + (j - 1) * sz, tmp) > 0) { memcpy(a + j * sz, a + (j - 1) * sz, sz); j--; }
        memcpy(a + j * sz, tmp, sz);
    }
}

static void (*atexit_fn[8])(void);
static int atexit_n;
int atexit(void (*f)(void)) { if (atexit_n >= 8) return -1; atexit_fn[atexit_n++] = f; return 0; }
void exit(int c) {
    while (atexit_n) atexit_fn[--atexit_n]();
    fflush(NULL);
    _exit(c);
}
void abort(void) { raise(SIGABRT); _exit(134); }

/* ------------------------------------------------------------------ */
/* stdio                                                               */
/* ------------------------------------------------------------------ */
struct _FILE {
    int fd, err, eof, mode;                 /* mode: 0 unbuffered, 1 line, 2 full */
    unsigned char *wbuf; size_t wlen;
    unsigned char *rbuf; size_t rpos, rlen;
    int unget;
};
static FILE f_in  = { 0, 0, 0, 2, 0, 0, 0, 0, 0, -1 };
static FILE f_out = { 1, 0, 0, 1, 0, 0, 0, 0, 0, -1 };
static FILE f_err = { 2, 0, 0, 0, 0, 0, 0, 0, 0, -1 };
FILE *stdin = &f_in, *stdout = &f_out, *stderr = &f_err;
static FILE *open_files[16];

static int wflush(FILE *f) {
    size_t off = 0;
    while (off < f->wlen) {
        ssize_t r = write(f->fd, f->wbuf + off, f->wlen - off);
        if (r < 0) { if (errno == EINTR) continue; f->err = 1; f->wlen = 0; return -1; }
        off += (size_t)r;
    }
    f->wlen = 0;
    return 0;
}
int fflush(FILE *f) {
    if (!f) {
        stdout->wlen ? wflush(stdout) : 0;
        for (int i = 0; i < 16; i++) if (open_files[i] && open_files[i]->wlen) wflush(open_files[i]);
        return 0;
    }
    return f->wlen ? wflush(f) : 0;
}
size_t fwrite(const void *p, size_t sz, size_t n, FILE *f) {
    const unsigned char *s = p;
    size_t total = sz * n;
    if (f->mode == 0) {
        size_t off = 0;
        while (off < total) {
            ssize_t r = write(f->fd, s + off, total - off);
            if (r < 0) { if (errno == EINTR) continue; f->err = 1; return off / (sz ? sz : 1); }
            off += (size_t)r;
        }
        return n;
    }
    if (!f->wbuf && !(f->wbuf = malloc(BUFSIZ))) { f->err = 1; return 0; }
    for (size_t i = 0; i < total; i++) {
        f->wbuf[f->wlen++] = s[i];
        if (f->wlen == BUFSIZ || (f->mode == 1 && s[i] == '\n')) if (wflush(f) < 0) return i / (sz ? sz : 1);
    }
    return n;
}
int fputc(int c, FILE *f) { unsigned char ch = (unsigned char)c; return fwrite(&ch, 1, 1, f) == 1 ? ch : EOF; }
int putc(int c, FILE *f) { return fputc(c, f); }
int putchar(int c) { return fputc(c, stdout); }
int fputs(const char *s, FILE *f) { size_t n = strlen(s); return fwrite(s, 1, n, f) == n ? 0 : EOF; }
int puts(const char *s) { fputs(s, stdout); fputc('\n', stdout); return 0; }

static int rfill(FILE *f) {
    if (!f->rbuf && !(f->rbuf = malloc(BUFSIZ))) return -1;
    if (f == stdin && stdout->wlen) wflush(stdout);
    for (;;) {
        ssize_t r = read(f->fd, f->rbuf, BUFSIZ);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) { f->err = 1; return -1; }
        if (r == 0) { f->eof = 1; return -1; }
        f->rpos = 0; f->rlen = (size_t)r;
        return 0;
    }
}
int fgetc(FILE *f) {
    if (f->unget >= 0) { int c = f->unget; f->unget = -1; return c; }
    if (f->rpos >= f->rlen && rfill(f) < 0) return EOF;
    return f->rbuf[f->rpos++];
}
int getc(FILE *f) { return fgetc(f); }
int getchar(void) { return fgetc(stdin); }
int ungetc(int c, FILE *f) { if (c == EOF) return EOF; f->unget = c; f->eof = 0; return c; }
int feof(FILE *f) { return f->eof; }
int ferror(FILE *f) { return f->err; }
int fileno(FILE *f) { return f->fd; }
size_t fread(void *p, size_t sz, size_t n, FILE *f) {
    unsigned char *d = p;
    size_t total = sz * n, i = 0;
    for (; i < total; i++) { int c = fgetc(f); if (c == EOF) break; d[i] = (unsigned char)c; }
    return sz ? i / sz : 0;
}
char *fgets(char *s, int n, FILE *f) {
    int i = 0;
    while (i < n - 1) {
        int c = fgetc(f);
        if (c == EOF) break;
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    if (!i) return NULL;
    s[i] = 0;
    return s;
}
ssize_t getline(char **line, size_t *cap, FILE *f) {
    if (!*line || !*cap) { *cap = 128; *line = malloc(*cap); if (!*line) return -1; }
    size_t n = 0;
    for (;;) {
        int c = fgetc(f);
        if (c == EOF) break;
        if (n + 2 > *cap) { *cap *= 2; char *t = realloc(*line, *cap); if (!t) return -1; *line = t; }
        (*line)[n++] = (char)c;
        if (c == '\n') break;
    }
    if (!n) return -1;
    (*line)[n] = 0;
    return (ssize_t)n;
}
FILE *fopen(const char *path, const char *mode) {
    int fl;
    switch (mode[0]) {
    case 'r': fl = strchr(mode, '+') ? O_RDWR : O_RDONLY; break;
    case 'w': fl = (strchr(mode, '+') ? O_RDWR : O_WRONLY) | O_CREAT | O_TRUNC; break;
    case 'a': fl = (strchr(mode, '+') ? O_RDWR : O_WRONLY) | O_CREAT | O_APPEND; break;
    default: errno = EINVAL; return NULL;
    }
    int fd = open(path, fl, 0666);
    if (fd < 0) return NULL;
    FILE *f = calloc(1, sizeof *f);
    if (!f) { close(fd); return NULL; }
    f->fd = fd; f->mode = 2; f->unget = -1;
    for (int i = 0; i < 16; i++) if (!open_files[i]) { open_files[i] = f; break; }
    return f;
}
int fclose(FILE *f) {
    int r = fflush(f);
    close(f->fd);
    for (int i = 0; i < 16; i++) if (open_files[i] == f) open_files[i] = NULL;
    free(f->wbuf); free(f->rbuf); free(f);
    return r;
}

/* formatted output */
struct out { char *buf; size_t cap, len; };
static void out_c(struct out *o, char c) { if (o->len + 1 < o->cap) o->buf[o->len] = c; o->len++; }
static void out_pad(struct out *o, int n, char c) { while (n-- > 0) out_c(o, c); }

static void fmt_num(struct out *o, unsigned long v, int neg, int base, int upper, int width, int prec,
                    int left, int zero, int plus, int space) {
    char tmp[24];
    int n = 0;
    const char *dg = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    if (!v && prec != 0) tmp[n++] = '0';
    while (v) { tmp[n++] = dg[v % (unsigned)base]; v /= (unsigned)base; }
    int digits = n;
    if (prec > digits) digits = prec;
    char sign = neg ? '-' : plus ? '+' : space ? ' ' : 0;
    int total = digits + (sign ? 1 : 0);
    if (!left && !(zero && prec < 0)) out_pad(o, width - total, ' ');
    if (sign) out_c(o, sign);
    if (!left && zero && prec < 0) out_pad(o, width - total, '0');
    out_pad(o, digits - n, '0');
    while (n) out_c(o, tmp[--n]);
    if (left) out_pad(o, width - total, ' ');
}

int vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap) {
    struct out o = { buf, cap, 0 };
    for (; *fmt; fmt++) {
        if (*fmt != '%') { out_c(&o, *fmt); continue; }
        fmt++;
        int left = 0, zero = 0, plus = 0, space = 0, alt = 0, width = 0, prec = -1, lng = 0;
        for (;; fmt++) {
            if (*fmt == '-') left = 1; else if (*fmt == '0') zero = 1; else if (*fmt == '+') plus = 1;
            else if (*fmt == ' ') space = 1; else if (*fmt == '#') alt = 1; else break;
        }
        if (*fmt == '*') { width = va_arg(ap, int); if (width < 0) { left = 1; width = -width; } fmt++; }
        else while (isdigit((unsigned char)*fmt)) width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.') {
            fmt++; prec = 0;
            if (*fmt == '*') { prec = va_arg(ap, int); fmt++; }
            else while (isdigit((unsigned char)*fmt)) prec = prec * 10 + (*fmt++ - '0');
        }
        while (*fmt == 'l' || *fmt == 'z' || *fmt == 'j' || *fmt == 't') { lng = 1; fmt++; }
        while (*fmt == 'h') fmt++;
        switch (*fmt) {
        case 'd': case 'i': {
            long v = lng ? va_arg(ap, long) : va_arg(ap, int);
            fmt_num(&o, v < 0 ? -(unsigned long)v : (unsigned long)v, v < 0, 10, 0, width, prec, left, zero, plus, space);
            break;
        }
        case 'u': case 'x': case 'X': case 'o': {
            unsigned long v = lng ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
            int base = *fmt == 'u' ? 10 : *fmt == 'o' ? 8 : 16;
            if (alt && base == 16 && v) { out_c(&o, '0'); out_c(&o, *fmt); }
            fmt_num(&o, v, 0, base, *fmt == 'X', width, prec, left, zero, 0, 0);
            break;
        }
        case 'p': {
            unsigned long v = (unsigned long)va_arg(ap, void *);
            out_c(&o, '0'); out_c(&o, 'x');
            fmt_num(&o, v, 0, 16, 0, width, prec, left, zero, 0, 0);
            break;
        }
        case 'c': {
            int c = va_arg(ap, int);
            if (!left) out_pad(&o, width - 1, ' ');
            out_c(&o, (char)c);
            if (left) out_pad(&o, width - 1, ' ');
            break;
        }
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            int n = (int)(prec >= 0 ? strnlen(s, (size_t)prec) : strlen(s));
            if (!left) out_pad(&o, width - n, ' ');
            for (int i = 0; i < n; i++) out_c(&o, s[i]);
            if (left) out_pad(&o, width - n, ' ');
            break;
        }
        case '%': out_c(&o, '%'); break;
        case 0: fmt--; break;
        default: out_c(&o, '%'); out_c(&o, *fmt); break;
        }
    }
    if (cap) buf[o.len < cap ? o.len : cap - 1] = 0;
    return (int)o.len;
}
int snprintf(char *b, size_t n, const char *f, ...) {
    va_list ap; va_start(ap, f); int r = vsnprintf(b, n, f, ap); va_end(ap); return r;
}
int sprintf(char *b, const char *f, ...) {
    va_list ap; va_start(ap, f); int r = vsnprintf(b, 1 << 30, f, ap); va_end(ap); return r;
}
int vfprintf(FILE *f, const char *fmt, va_list ap) {
    char small[512];
    va_list ap2; va_copy(ap2, ap);
    int n = vsnprintf(small, sizeof small, fmt, ap);
    if (n < (int)sizeof small) { fwrite(small, 1, (size_t)n, f); va_end(ap2); return n; }
    char *big = malloc((size_t)n + 1);
    if (big) { vsnprintf(big, (size_t)n + 1, fmt, ap2); fwrite(big, 1, (size_t)n, f); free(big); }
    va_end(ap2);
    return n;
}
int vprintf(const char *f, va_list ap) { return vfprintf(stdout, f, ap); }
int printf(const char *f, ...) { va_list ap; va_start(ap, f); int r = vfprintf(stdout, f, ap); va_end(ap); return r; }
int fprintf(FILE *o, const char *f, ...) { va_list ap; va_start(ap, f); int r = vfprintf(o, f, ap); va_end(ap); return r; }
void perror(const char *s) {
    if (s && *s) fprintf(stderr, "%s: ", s);
    fprintf(stderr, "%s\n", strerror(errno));
}

/* ------------------------------------------------------------------ */
/* exec family                                                         */
/* ------------------------------------------------------------------ */
int execv(const char *p, char *const a[]) { return execve(p, a, environ); }
int execvp(const char *file, char *const argv[]) {
    if (strchr(file, '/')) return execve(file, argv, environ);
    const char *path = getenv("PATH");
    if (!path) path = "/bin:/usr/bin:/usr/local/bin";
    char buf[PATH_MAX];
    int err = ENOENT;
    while (*path) {
        size_t n = strcspn(path, ":");
        if (n + strlen(file) + 2 < sizeof buf) {
            memcpy(buf, path, n); buf[n] = '/'; strcpy(buf + n + 1, file);
            execve(buf, argv, environ);
            if (errno == EACCES) err = EACCES;
        }
        path += n;
        if (*path == ':') path++;
    }
    errno = err;
    return -1;
}

/* ------------------------------------------------------------------ */
/* directories, glob, passwd                                           */
/* ------------------------------------------------------------------ */
struct _DIR { int fd; char buf[1024]; int pos, len; struct dirent ent; };
DIR *opendir(const char *p) {
    int fd = open(p, O_RDONLY);
    if (fd < 0) return NULL;
    DIR *d = calloc(1, sizeof *d);
    if (!d) { close(fd); return NULL; }
    d->fd = fd;
    return d;
}
struct dirent *readdir(DIR *d) {
    if (d->pos >= d->len) {
        int n = getdents64(d->fd, d->buf, sizeof d->buf);
        if (n <= 0) return NULL;
        d->pos = 0; d->len = n;
    }
    char *r = d->buf + d->pos;
    d->ent.d_ino = *(unsigned long *)r;
    d->ent.d_reclen = *(unsigned short *)(r + 16);
    d->ent.d_type = (unsigned char)r[18];
    strncpy(d->ent.d_name, r + 19, 255);
    d->ent.d_name[255] = 0;
    d->pos += d->ent.d_reclen;
    return &d->ent;
}
int closedir(DIR *d) { close(d->fd); free(d); return 0; }

int fnmatch(const char *p, const char *s, int flags) {
    (void)flags;
    for (; *p; p++, s++) {
        if (*p == '*') {
            while (p[1] == '*') p++;
            if (!p[1]) return 0;
            for (; *s; s++) if (!fnmatch(p + 1, s, 0)) return 0;
            return !fnmatch(p + 1, s, 0) ? 0 : 1;
        }
        if (!*s) return 1;
        if (*p == '?') continue;
        if (*p == '[') {
            int neg = 0, ok = 0;
            const char *q = p + 1;
            if (*q == '!' || *q == '^') { neg = 1; q++; }
            for (int first = 1; *q && (*q != ']' || first); q++, first = 0) {
                if (q[1] == '-' && q[2] && q[2] != ']') { if (*s >= *q && *s <= q[2]) ok = 1; q += 2; }
                else if (*q == *s) ok = 1;
            }
            if (ok == neg) return 1;
            p = q;
            continue;
        }
        if (*p == '\\' && p[1]) p++;
        if (*p != *s) return 1;
    }
    return *s ? 1 : 0;
}

static int has_magic(const char *s) { return strpbrk(s, "*?[") != NULL; }
static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int add_path(glob_t *g, const char *s) {
    char **v = realloc(g->gl_pathv, (g->gl_pathc + 2) * sizeof *v);
    if (!v) return -1;
    g->gl_pathv = v;
    if (!(v[g->gl_pathc] = strdup(s))) return -1;
    v[++g->gl_pathc] = NULL;
    return 0;
}
/* expand the remaining pattern 'rest' below directory prefix 'pre' */
static int glob_walk(glob_t *g, char *pre, const char *rest) {
    while (*rest == '/') { size_t n = strlen(pre); if (n + 1 < PATH_MAX) { pre[n] = '/'; pre[n + 1] = 0; } rest++; }
    if (!*rest) return add_path(g, pre);
    size_t cl = strcspn(rest, "/");
    char comp[PATH_MAX];
    if (cl >= sizeof comp) return 0;
    memcpy(comp, rest, cl); comp[cl] = 0;
    const char *next = rest + cl;
    size_t pl = strlen(pre);
    if (!has_magic(comp)) {
        if (pl + cl + 1 >= PATH_MAX) return 0;
        memcpy(pre + pl, comp, cl + 1);
        struct stat st;
        int r = 0;
        if (stat(pre, &st) == 0) r = glob_walk(g, pre, next);
        pre[pl] = 0;
        return r;
    }
    DIR *d = opendir(pl ? pre : ".");
    if (!d) return 0;
    char *names[512]; int nn = 0;
    struct dirent *e;
    while ((e = readdir(d)) && nn < 512) {
        if (e->d_name[0] == '.' && comp[0] != '.') continue;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (fnmatch(comp, e->d_name, 0) == 0) names[nn++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)nn, sizeof *names, cmp_str);
    int r = 0;
    for (int i = 0; i < nn; i++) {
        if (!r && pl + strlen(names[i]) + 1 < PATH_MAX) {
            strcpy(pre + pl, names[i]);
            r = glob_walk(g, pre, next);
            pre[pl] = 0;
        }
        free(names[i]);
    }
    return r;
}
int glob(const char *pat, int flags, int (*err)(const char *, int), glob_t *g) {
    (void)err;
    g->gl_pathc = 0; g->gl_pathv = NULL; g->gl_offs = 0;
    char pre[PATH_MAX] = "";
    if (strlen(pat) >= PATH_MAX) return GLOB_NOMATCH;
    size_t before = g->gl_pathc;
    glob_walk(g, pre, pat);
    if (g->gl_pathc == before) {
        if (flags & GLOB_NOCHECK) { add_path(g, pat); return 0; }
        return GLOB_NOMATCH;
    }
    return 0;
}
void globfree(glob_t *g) {
    for (size_t i = 0; i < g->gl_pathc; i++) free(g->gl_pathv[i]);
    free(g->gl_pathv);
    g->gl_pathv = NULL; g->gl_pathc = 0;
}

static struct passwd pw_root = { "root", "x", 0, 0, "root", "/home/user", "/bin/nsh" };
struct passwd *getpwuid(uid_t u) {
    if (u != 0) return NULL;
    const char *h = getenv("HOME");
    pw_root.pw_dir = (char *)(h ? h : "/home/user");
    return &pw_root;
}
struct passwd *getpwnam(const char *n) { return strcmp(n, "root") ? NULL : getpwuid(0); }

/* ------------------------------------------------------------------ */
/* program start                                                       */
/* ------------------------------------------------------------------ */
extern int main(int, char **, char **);
void __start_c(long argc, char **argv, char **envp) {
    environ = envp;
    exit(main((int)argc, argv, envp));
}
