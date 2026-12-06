/* kernel.h - declarations shared by all kernel modules */
#ifndef KERNEL_H
#define KERNEL_H

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef unsigned long  u64;
typedef signed char    s8;
typedef short          s16;
typedef int            s32;
typedef long           s64;

#define NULL ((void *)0)

#ifndef KVERSION
#define KVERSION "3.0-dev"
#endif

/* Linux x86_64 errno values (the syscall ABI follows Linux) */
#define EPERM        1
#define ENOENT       2
#define ESRCH        3
#define EINTR        4
#define EIO          5
#define ENOEXEC      8
#define E2BIG        7
#define EBADF        9
#define ECHILD      10
#define EAGAIN      11
#define ENOMEM      12
#define EACCES      13
#define EFAULT      14
#define EEXIST      17
#define ENOTDIR     20
#define EISDIR      21
#define EINVAL      22
#define EMFILE      24
#define ENOTTY      25
#define EFBIG       27
#define ENOSPC      28
#define ESPIPE      29
#define EPIPE       32
#define ERANGE      34
#define ENAMETOOLONG 36
#define ENODEV 19
#define EBUSY 16
#define ENOSYS      38
#define ENOTEMPTY   39
#define ENETUNREACH 101
#define ETIMEDOUT   110

/* register state saved on every kernel entry (interrupt, exception, syscall);
 * the order matches the push order in arch.asm */
struct trapframe {
    u64 r15, r14, r13, r12, r11, r10, r9, r8, rbp, rdi, rsi, rdx, rcx, rbx, rax;
    u64 vec, err;
    u64 rip, cs, rflags, rsp, ss;
};

/* ---------- port I/O ---------- */
static inline void outb(u16 port, u8 v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port)); }
static inline u8 inb(u16 port) { u8 v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port)); return v; }
static inline void outl(u16 port, u32 v) { __asm__ volatile("outl %0, %1" : : "a"(v), "Nd"(port)); }
static inline u32 inl(u16 port) { u32 v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port)); return v; }
static inline void outw(u16 port, u16 v) { __asm__ volatile("outw %0, %1" : : "a"(v), "Nd"(port)); }

/* ---------- memory/string helpers (kernel.c) ---------- */
void *memset(void *d, int c, u64 n);
void *memcpy(void *d, const void *s, u64 n);
void *memmove(void *d, const void *s, u64 n);
int   memcmp(const void *a, const void *b, u64 n);
u64   strlen(const char *s);
int   strcmp(const char *a, const char *b);
char *strcpy(char *d, const char *s);

/* ---------- console (kernel.c) ---------- */
extern u8  color;
extern int gfx, cols, rows;
extern u32 scr_w, scr_h;
extern int kmsg_enabled;
extern char kmsg_buf[];
extern u64  kmsg_len;
void putc(char c);
void puts(const char *s);
void put_dec(u64 v);
void put_hex(u64 v);
void klog(const char *s);
void syscall_init(void);
void kpanic(const char *msg) __attribute__((noreturn));

/* ---------- arch (arch.c / arch.asm) ---------- */
extern u64 cur_kstack_top;
extern volatile u64 ticks;               /* 100 Hz timer ticks since boot */
#define HZ 100
void arch_init(void);
void set_kernel_stack(u64 top);          /* TSS.rsp0 + syscall entry stack */
void switch_to(u64 *old_ksp, u64 new_ksp);
extern void trap_return(void);
static inline u64 read_cr2(void) { u64 v; __asm__ volatile("mov %%cr2, %0" : "=r"(v)); return v; }
static inline u64 read_cr3(void) { u64 v; __asm__ volatile("mov %%cr3, %0" : "=r"(v)); return v; }
static inline void write_cr3(u64 v) { __asm__ volatile("mov %0, %%cr3" : : "r"(v) : "memory"); }
static inline void invlpg(u64 va) { __asm__ volatile("invlpg (%0)" : : "r"(va) : "memory"); }
void trap_handler(struct trapframe *tf);

/* ---------- memory manager (mm.c) ---------- */
#define PAGE_SIZE 4096UL
void  pmm_init(void);
u64   pmm_alloc(void);                   /* one zeroed 4 KB frame, 0 if out of memory */
u64   pmm_alloc_contig(u64 npages);      /* contiguous zeroed frames, 0 if none */
void  pmm_free(u64 phys);
u64   pmm_free_pages(void);
u64   pmm_total_pages(void);
void  heap_init(void);
void *kmalloc(u64 n);
void *kzalloc(u64 n);
void *krealloc(void *p, u64 n);
void  kfree(void *p);

/* ---------- filesystem (fs.c) ---------- */
#define FS_NAME_MAX 27
#define FS_PATH_MAX 256
enum { FT_FREE = 0, FT_FILE, FT_DIR, FT_CHR };
enum { DEV_NONE = 0, DEV_NULL, DEV_ZERO, DEV_TTY, DEV_KMSG, DEV_INPUT, DEV_FB,
       DEV_PTMX = 8,     /* 8..11  /dev/ptmx0..3: pty masters */
       DEV_PTS  = 12 };  /* 12..15 /dev/pts0..3:  pty slaves  */
#define NPTYS 4
#define PTY_CLAIM   0x5430
#define PTY_RELEASE 0x5431

/* graphics: /dev/fb0 and /dev/input (see input.c) */
struct fb_info { u32 width, height, pitch, bpp; u64 size; };
struct input_event { u8 type, a, code, pad; s16 dx, dy; };   /* type 1 = key (a: bit0 released, bit1 extended, code = scancode),
                                                                type 2 = mouse (a = buttons, dx/dy = motion, y down) */
#define FB_GETINFO    0x4600
#define FB_MAP        0x4601
#define INPUT_GRAB    0x4900
#define INPUT_RELEASE 0x4901
#define USER_FB       0x0000008090000000UL                  /* where /dev/fb0 is mapped */
void input_init(void);
void mouse_irq(void);
int  input_grabbed(void);
void input_push_key(u8 code, u8 flags);
s64  input_read(void *buf, u64 n, int nonblock);
s64  gfx_ioctl(int dev, u64 req, u64 arg);
void gfx_release(int pid);
void console_set_enabled(int on);
void console_fbinfo(u64 *phys, u32 *w, u32 *h, u32 *pitch, u32 *bpp);
int  proc_map_phys(u64 va, u64 pa, u64 size);
struct inode {
    char name[FS_NAME_MAX + 1];
    u8   type, dev;
    u16  mode;
    int  parent;
    u8  *data;
    u64  size, cap;
};
extern struct inode fs_nodes[];
#define FS_MAX 1024
void fs_init(void);
int  fs_lookup(int cwd, const char *path);           /* node or -errno */
int  fs_create(int cwd, const char *path, int type, int dev, int mode);
int  fs_unlink(int cwd, const char *path, int want_dir);
int  fs_rename(int cwd, const char *from, const char *to);
s64  fs_read(int node, u64 off, void *buf, u64 n);
s64  fs_write(int node, u64 off, const void *buf, u64 n);
int  fs_truncate(int node, u64 size);
int  fs_nth_child(int dir, int n);                   /* n-th child of dir, or -1 */
void fs_path(int node, char *out, int max);
int  fs_mkdir_p(const char *path);
void fs_load_initrd(void);
int  fs_count_used(void);

/* ---------- tty (tty.c) ---------- */
void tty_init(void);
void kbd_irq(void);
s64  tty_read(int idx, void *buf, u64 n);              /* idx 0 = console, 1.. = pty slave; blocking; may return -EINTR */
s64  tty_write(int idx, const void *buf, u64 n);
int  tty_ioctl(int idx, u64 req, u64 arg);
void tty_console_setsid(int pid);
s64  pty_master_read(int i, void *buf, u64 n, int nonblock);
s64  pty_master_write(int i, const void *buf, u64 n);
int  pty_ioctl(int i, u64 req, u64 arg);
void pty_release(int pid);
void pat_init(void);
void kbd_feed(u8 scancode);                          /* one PS/2 set-1 scancode byte (PS/2 or USB keyboard) */
void input_push_mouse(int buttons, int dx, int dy);   /* dy: positive = down */
void usb_init(void);
void usb_poll(void);
s64  usb_info(u64 index, u64 uout);
u32   pci_rd(int bus, int dev, int fn, int off);      /* PCI configuration space (mechanism #1) */
void  pci_wr(int bus, int dev, int fn, int off, u32 v);
void *map_mmio(u64 phys);                              /* uncached kernel mapping of a device register window */
/* networking (net.c): NIC drivers + Ethernet / ARP / IPv4 / ICMP */
void net_init(void);
void net_poll(void);                                   /* called from the timer interrupt (100 Hz) */
s64  net_info(u64 uout);
s64  net_config(u64 ip, u64 mask, u64 gw);
s64  net_ping(u64 ip, u64 timeout_ms);
extern int pat_wc;

/* ---------- processes (proc.c) ---------- */
#define USER_BASE  0x0000008000000000UL     /* first user virtual address (PML4 slot 1) */
#define USER_TOP   0x0000008100000000UL     /* end of user space */
#define USER_STACK_TOP 0x0000008080000000UL
#define USER_STACK_MAX (8UL << 20)          /* 8 MB, mapped on demand */
#define NPROC 64
#define NFD   32

enum { P_UNUSED = 0, P_RUNNABLE, P_SLEEPING, P_ZOMBIE };

struct file;
struct sigaction_k { u64 handler; u64 flags; u64 restorer; u64 mask; };

struct proc {
    int  pid, ppid, pgid, state;
    u64  cr3;
    u64  kstack;            /* base of the 16 KB kernel stack */
    u64  ksp;               /* saved kernel stack pointer while switched out */
    int  exit_status;       /* wait4()-style status word */
    u32  sig_pending, sig_mask;
    u32  cloexec;           /* bit n set = fd n closes on execve */
    int  umask;
    u64  sysnr;             /* number of the syscall in progress (for SA_RESTART) */
    struct sigaction_k sigact[32];
    struct file *fd[NFD];
    int  cwd;
    u64  brk_start, brk;
    void *wchan;
    u64  wake_tick;
    u64  slice;
    char name[24];
};
extern struct proc procs[NPROC];
extern struct proc *cur;

void proc_init(void);
int  proc_spawn_init(const char *path);
void sched(void);
void sleep_on(void *chan);          /* state=SLEEPING, switch away; returns after wakeup() */
void wakeup(void *chan);
void sig_send(struct proc *p, int sig);
void sig_send_pgrp(int pgid, int sig);
int  sig_interrupted(void);         /* nonzero if an unblocked signal is pending for cur */
void signals_deliver(struct trapframe *tf);
s64  do_sigreturn(struct trapframe *tf);
void timer_tick(struct trapframe *tf);
void proc_user_fault(struct trapframe *tf, const char *what);
int  do_fork(struct trapframe *tf);
void yield(void);
int  do_execve(struct trapframe *tf, const char *path, u64 argv, u64 envp);
void do_exit(int status) __attribute__((noreturn));
void do_exit_signal(int sig) __attribute__((noreturn));
s64  do_wait4(int pid, u64 status_ptr, int options);
s64  do_brk(u64 addr);
int  vm_page_present(u64 cr3, u64 va);
int  user_page_fault(u64 addr);     /* demand paging; 1 if handled */
int  uptr_ok(u64 p, u64 len);       /* range inside user space and mapped */
int  copy_from_user(void *dst, u64 src, u64 n);
int  copy_to_user(u64 dst, const void *src, u64 n);
s64  strncpy_from_user(char *dst, u64 src, u64 max);

/* ---------- syscalls (syscall.c) ---------- */
s64  syscall_dispatch(struct trapframe *tf);
void files_init_std(struct proc *p);
void files_close_all(struct proc *p);
void files_close_fd(struct proc *p, int fd);
void files_dup_all(struct proc *child, struct proc *parent);

#endif
