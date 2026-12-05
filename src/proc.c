/* proc.c - processes, scheduler, address spaces, ELF loader, fork/exec/exit/wait, signals
 *
 * Every process has its own PML4. Slot 0 (the first 512 GB: kernel, identity-mapped RAM,
 * framebuffer) is shared with all processes; slot 1 (USER_BASE..USER_TOP) is private.
 * The kernel runs with interrupts off; the only places that wait for interrupts are the
 * idle loop in sched() and user mode. Scheduling is round-robin and preempts user mode.
 */
#include "kernel.h"

struct proc procs[NPROC];
struct proc *cur;

#define KSTACK_PAGES 4
#define KSTACK_SIZE  (KSTACK_PAGES * PAGE_SIZE)
#define SLICE_TICKS  5                      /* 50 ms */

static u64 sched_ksp;                       /* scheduler context (boot stack) */
static u64 kernel_cr3;
static int next_pid = 1;

#define PTE_P 1UL
#define PTE_W 2UL
#define PTE_U 4UL
#define ADDR_MASK 0x000FFFFFFFFFF000UL
#define PTE_DEV (1UL << 9)                  /* software bit: maps device memory, not owned by the process */

/* ============================================================
 * address spaces
 * ============================================================ */
static u64 *vm_pte(u64 cr3, u64 va, int create) {
    u64 *t = (u64 *)cr3;
    for (int lvl = 3; lvl >= 1; lvl--) {
        u64 *e = &t[(va >> (12 + 9 * lvl)) & 511];
        if (!(*e & PTE_P)) {
            if (!create) return 0;
            u64 f = pmm_alloc();
            if (!f) return 0;
            *e = f | PTE_P | PTE_W | PTE_U;
        }
        t = (u64 *)(*e & ADDR_MASK);
    }
    return &t[(va >> 12) & 511];
}

int vm_page_present(u64 cr3, u64 va) {
    u64 *pte = vm_pte(cr3, va, 0);
    return pte && (*pte & PTE_P);
}

static u64 vm_alloc(u64 cr3, u64 va) {      /* make sure the page at va is mapped; returns frame */
    u64 *pte = vm_pte(cr3, va, 1);
    if (!pte) return 0;
    if (*pte & PTE_P) return *pte & ADDR_MASK;
    u64 f = pmm_alloc();
    if (!f) return 0;
    *pte = f | PTE_P | PTE_W | PTE_U;
    return f;
}

/* copy n bytes (or zeros when src is NULL) into another address space, mapping pages */
static int vm_copy_in(u64 cr3, u64 va, const void *src, u64 n) {
    const u8 *s = src;
    while (n) {
        u64 f = vm_alloc(cr3, va & ~(PAGE_SIZE - 1));
        if (!f) return -ENOMEM;
        u64 off = va & (PAGE_SIZE - 1);
        u64 chunk = PAGE_SIZE - off;
        if (chunk > n) chunk = n;
        if (s) { memcpy((void *)(f + off), s, chunk); s += chunk; }
        va += chunk; n -= chunk;
    }
    return 0;
}

static u64 vm_new(void) {
    u64 pml4 = pmm_alloc();
    if (!pml4) return 0;
    ((u64 *)pml4)[0] = ((u64 *)kernel_cr3)[0];      /* shared kernel half */
    return pml4;
}

static void vm_destroy(u64 cr3) {
    u64 *pml4 = (u64 *)cr3;
    if (pml4[1] & PTE_P) {
        u64 *pdpt = (u64 *)(pml4[1] & ADDR_MASK);
        for (int i = 0; i < 512; i++) {
            if (!(pdpt[i] & PTE_P)) continue;
            u64 *pd = (u64 *)(pdpt[i] & ADDR_MASK);
            for (int j = 0; j < 512; j++) {
                if (!(pd[j] & PTE_P)) continue;
                u64 *pt = (u64 *)(pd[j] & ADDR_MASK);
                for (int k = 0; k < 512; k++)
                    if ((pt[k] & PTE_P) && !(pt[k] & PTE_DEV)) pmm_free(pt[k] & ADDR_MASK);
                pmm_free((u64)pt);
            }
            pmm_free((u64)pd);
        }
        pmm_free((u64)pdpt);
    }
    pmm_free(cr3);
}

static u64 vm_clone(u64 src) {
    u64 dst = vm_new();
    if (!dst) return 0;
    u64 *pml4 = (u64 *)src;
    if (!(pml4[1] & PTE_P)) return dst;
    u64 *pdpt = (u64 *)(pml4[1] & ADDR_MASK);
    for (u64 i = 0; i < 512; i++) {
        if (!(pdpt[i] & PTE_P)) continue;
        u64 *pd = (u64 *)(pdpt[i] & ADDR_MASK);
        for (u64 j = 0; j < 512; j++) {
            if (!(pd[j] & PTE_P)) continue;
            u64 *pt = (u64 *)(pd[j] & ADDR_MASK);
            for (u64 k = 0; k < 512; k++) {
                if (!(pt[k] & PTE_P)) continue;
                u64 va = (1UL << 39) | (i << 30) | (j << 21) | (k << 12);
                if (pt[k] & PTE_DEV) {                      /* device memory (framebuffer): share, never copy */
                    u64 *dp = vm_pte(dst, va, 1);
                    if (!dp) { vm_destroy(dst); return 0; }
                    *dp = pt[k];
                    continue;
                }
                u64 f = vm_alloc(dst, va);
                if (!f) { vm_destroy(dst); return 0; }
                memcpy((void *)f, (void *)(pt[k] & ADDR_MASK), PAGE_SIZE);
            }
        }
    }
    return dst;
}

/* map physical device memory (the framebuffer) into the current process */
int proc_map_phys(u64 va, u64 pa, u64 size) {
    for (u64 off = 0; off < size; off += PAGE_SIZE) {
        u64 *pte = vm_pte(cur->cr3, va + off, 1);
        if (!pte) return -1;
        u64 phys = pa + off;
        *pte = phys | PTE_P | PTE_W | PTE_U | PTE_DEV | (phys >= 0xC0000000UL ? (pat_wc ? 0x08UL : 0x18UL) : 0);   /* above 3 GB: write-combining (PAT entry 1) or uncached */
    }
    write_cr3(cur->cr3);                                    /* flush the TLB */
    return 0;
}

/* demand paging: stack and heap pages are mapped on first touch */
int user_page_fault(u64 addr) {
    if (!cur || !cur->cr3) return 0;
    int ok = 0;
    if (addr >= USER_STACK_TOP - USER_STACK_MAX && addr < USER_STACK_TOP) ok = 1;
    else if (addr >= cur->brk_start && addr < cur->brk) ok = 1;
    if (!ok) return 0;
    u64 page = addr & ~(PAGE_SIZE - 1);
    if (vm_page_present(cur->cr3, page)) return 0;  /* a protection fault, not a missing page */
    return vm_alloc(cur->cr3, page) != 0;
}

int uptr_ok(u64 p, u64 len) {
    if (p < USER_BASE || p >= USER_TOP || len > USER_TOP - p || !cur) return 0;
    for (u64 a = p & ~(PAGE_SIZE - 1); a < p + len; a += PAGE_SIZE)
        if (!vm_page_present(cur->cr3, a) && !user_page_fault(a)) return 0;
    return 1;
}

int copy_from_user(void *dst, u64 src, u64 n) {
    if (!uptr_ok(src, n)) return -EFAULT;
    memcpy(dst, (void *)src, n);
    return 0;
}

int copy_to_user(u64 dst, const void *src, u64 n) {
    if (!uptr_ok(dst, n)) return -EFAULT;
    memcpy((void *)dst, src, n);
    return 0;
}

s64 strncpy_from_user(char *dst, u64 src, u64 max) {
    for (u64 i = 0; i < max; i++) {
        u64 a = src + i;
        if ((i == 0 || !(a & (PAGE_SIZE - 1))) && !uptr_ok(a, 1)) return -EFAULT;
        dst[i] = *(char *)a;
        if (!dst[i]) return (s64)i;
    }
    return -ENAMETOOLONG;
}

s64 do_brk(u64 addr) {
    if (!addr) return (s64)cur->brk;
    if (addr < cur->brk_start || addr - cur->brk_start > (1UL << 30)) return (s64)cur->brk;
    if (addr < cur->brk) {                          /* give whole pages back */
        for (u64 a = (addr + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1); a < cur->brk; a += PAGE_SIZE) {
            u64 *pte = vm_pte(cur->cr3, a, 0);
            if (pte && (*pte & PTE_P)) { pmm_free(*pte & ADDR_MASK); *pte = 0; invlpg(a); }
        }
    }
    cur->brk = addr;
    return (s64)addr;
}

/* ============================================================
 * process table, scheduler, sleeping
 * ============================================================ */
static struct proc *alloc_proc(void) {
    for (int i = 0; i < NPROC; i++) {
        struct proc *p = &procs[i];
        if (p->state != P_UNUSED) continue;
        u64 ks = pmm_alloc_contig(KSTACK_PAGES);
        if (!ks) return 0;
        memset(p, 0, sizeof *p);
        p->kstack = ks;
        p->pid = next_pid++;
        p->state = P_SLEEPING;              /* not runnable until fully set up */
        p->umask = 022;
        return p;
    }
    return 0;
}

static void free_proc(struct proc *p) {
    for (u64 i = 0; i < KSTACK_PAGES; i++) pmm_free(p->kstack + i * PAGE_SIZE);
    memset(p, 0, sizeof *p);
}

static struct proc *find_pid(int pid) {
    for (int i = 0; i < NPROC; i++)
        if (procs[i].state != P_UNUSED && procs[i].pid == pid) return &procs[i];
    return 0;
}

/* lay out a fresh kernel stack so that switch_to() "returns" into trap_return, which
 * pops the trap frame and IRETQs into user mode */
static void setup_kstack(struct proc *p, const struct trapframe *src) {
    u64 top = p->kstack + KSTACK_SIZE;
    struct trapframe *t = (struct trapframe *)(top - sizeof *t);
    *t = *src;
    t->rax = 0;
    u64 *sp = (u64 *)t;
    *--sp = (u64)trap_return;
    for (int i = 0; i < 6; i++) *--sp = 0;  /* r15 r14 r13 r12 rbx rbp */
    p->ksp = (u64)sp;
}

void proc_init(void) {
    memset(procs, 0, sizeof procs);
    kernel_cr3 = read_cr3() & ~0xFFFUL;
    cur = 0;
}

void yield(void) {
    cur->state = P_RUNNABLE;
    switch_to(&cur->ksp, sched_ksp);
}

void sleep_on(void *chan) {
    cur->wchan = chan;
    cur->state = P_SLEEPING;
    switch_to(&cur->ksp, sched_ksp);
    cur->wchan = 0;
}

void wakeup(void *chan) {
    for (int i = 0; i < NPROC; i++)
        if (procs[i].state == P_SLEEPING && procs[i].wchan == chan) procs[i].state = P_RUNNABLE;
}

void timer_tick(struct trapframe *tf) {
    for (int i = 0; i < NPROC; i++) {
        struct proc *p = &procs[i];
        if (p->state == P_SLEEPING && p->wake_tick && ticks >= p->wake_tick) {
            p->wake_tick = 0;
            p->state = P_RUNNABLE;
        }
    }
    if (cur && (tf->cs & 3) == 3 && cur->slice && --cur->slice == 0) yield();
}

void sched(void) {
    int last = 0;
    for (;;) {
        struct proc *next = 0;
        for (int n = 1; n <= NPROC; n++) {
            struct proc *p = &procs[(last + n) % NPROC];
            if (p->state == P_RUNNABLE) { next = p; last = (int)(p - procs); break; }
        }
        if (!next) {                        /* idle: wait for an interrupt */
            __asm__ volatile("sti; hlt; cli");
            continue;
        }
        cur = next;
        cur->slice = SLICE_TICKS;
        set_kernel_stack(cur->kstack + KSTACK_SIZE);
        write_cr3(cur->cr3);
        switch_to(&sched_ksp, cur->ksp);
        cur = 0;
    }
}

/* ============================================================
 * ELF64 loader and execve
 * ============================================================ */
struct elf_hdr {
    u8 ident[16]; u16 type, machine; u32 version;
    u64 entry, phoff, shoff; u32 flags;
    u16 ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};
struct elf_phdr { u32 type, flags; u64 offset, vaddr, paddr, filesz, memsz, align; };

#define ARG_MAX  65536
#define MAX_ARGS 128

static void set_name(struct proc *p, const char *path) {
    const char *b = path;
    for (const char *s = path; *s; s++) if (*s == '/') b = s + 1;
    int i = 0;
    while (b[i] && i < (int)sizeof p->name - 1) { p->name[i] = b[i]; i++; }
    p->name[i] = 0;
}

/* Build a new address space from an ELF file and switch process p to it.
 * On failure the process is left untouched. argv/envp are kernel pointers. */
static int load_image(struct proc *p, const char *path, char **argv, int argc,
                      char **envp, int envc, struct trapframe *tf) {
    int n = fs_lookup(p->cwd, path);
    if (n < 0) return n;
    struct inode *in = &fs_nodes[n];
    if (in->type != FT_FILE) return -EACCES;
    if (!(in->mode & 0111)) return -EACCES;
    if (in->size < sizeof(struct elf_hdr)) return -ENOEXEC;
    const u8 *img = in->data;
    const struct elf_hdr *h = (const struct elf_hdr *)img;
    if (h->ident[0] != 0x7F || h->ident[1] != 'E' || h->ident[2] != 'L' || h->ident[3] != 'F' ||
        h->ident[4] != 2 || h->ident[5] != 1 || h->type != 2 || h->machine != 62 ||
        h->phentsize != sizeof(struct elf_phdr) || h->phnum == 0 || h->phnum > 16 ||
        h->phoff + (u64)h->phnum * sizeof(struct elf_phdr) > in->size)
        return -ENOEXEC;

    u64 cr3 = vm_new();
    if (!cr3) return -ENOMEM;

    u64 end = 0;
    int r = 0;
    const struct elf_phdr *ph = (const struct elf_phdr *)(img + h->phoff);
    for (int i = 0; i < h->phnum; i++) {
        if (ph[i].type != 1) continue;                       /* PT_LOAD */
        u64 va = ph[i].vaddr, fsz = ph[i].filesz, msz = ph[i].memsz;
        if (fsz > msz || ph[i].offset + fsz > in->size || ph[i].offset + fsz < ph[i].offset ||
            va < USER_BASE || va + msz < va || va + msz > USER_BASE + (1UL << 30)) {
            r = -ENOEXEC; goto bad;
        }
        if ((r = vm_copy_in(cr3, va, img + ph[i].offset, fsz)) < 0) goto bad;
        if (msz > fsz && (r = vm_copy_in(cr3, va + fsz, 0, msz - fsz)) < 0) goto bad;
        if (va + msz > end) end = va + msz;
    }
    if (!end) { r = -ENOEXEC; goto bad; }

    /* initial stack: strings, then argc / argv[] / envp[] / auxv (System V layout) */
    u64 sp = USER_STACK_TOP - 16;
    u64 *ptrs = kmalloc((u64)(argc + envc + 2 + 4 + 2) * 8);
    if (!ptrs) { r = -ENOMEM; goto bad; }
    u64 *uargv = ptrs, *uenvp = ptrs + argc + 1;
    for (int i = envc - 1; i >= 0; i--) {
        u64 len = strlen(envp[i]) + 1;
        sp -= len;
        if ((r = vm_copy_in(cr3, sp, envp[i], len)) < 0) { kfree(ptrs); goto bad; }
        uenvp[i] = sp;
    }
    for (int i = argc - 1; i >= 0; i--) {
        u64 len = strlen(argv[i]) + 1;
        sp -= len;
        if ((r = vm_copy_in(cr3, sp, argv[i], len)) < 0) { kfree(ptrs); goto bad; }
        uargv[i] = sp;
    }
    uargv[argc] = 0;
    uenvp[envc] = 0;

    u64 words = 1 + (u64)(argc + 1) + (u64)(envc + 1) + 4;
    sp = (sp - words * 8) & ~15UL;
    u64 *blk = kmalloc(words * 8);
    if (!blk) { kfree(ptrs); r = -ENOMEM; goto bad; }
    u64 w = 0;
    blk[w++] = (u64)argc;
    for (int i = 0; i <= argc; i++) blk[w++] = uargv[i];
    for (int i = 0; i <= envc; i++) blk[w++] = uenvp[i];
    blk[w++] = 6;  blk[w++] = PAGE_SIZE;                     /* AT_PAGESZ */
    blk[w++] = 0;  blk[w++] = 0;                             /* AT_NULL   */
    r = vm_copy_in(cr3, sp, blk, words * 8);
    kfree(blk); kfree(ptrs);
    if (r < 0) goto bad;

    /* commit */
    u64 old = p->cr3;
    p->cr3 = cr3;
    p->brk_start = p->brk = (end + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (p == cur) write_cr3(cr3);
    if (old) vm_destroy(old);

    memset(tf, 0, sizeof *tf);
    tf->rip = h->entry; tf->cs = 0x23; tf->ss = 0x1B;
    tf->rflags = 0x202; tf->rsp = sp;

    for (int s = 1; s < 32; s++)                              /* handlers reset, ignores stay */
        if (p->sigact[s].handler != 1) memset(&p->sigact[s], 0, sizeof p->sigact[s]);
    for (int fd = 0; fd < NFD; fd++)
        if (p->cloexec & (1u << fd)) files_close_fd(p, fd);
    p->cloexec = 0;
    set_name(p, path);
    return 0;

bad:
    vm_destroy(cr3);
    return r;
}

static int copy_strvec(u64 uvec, char **out, int max, char *blob, u64 *used) {
    if (!uvec) return 0;
    for (int i = 0; i < max; i++) {
        u64 ptr;
        if (copy_from_user(&ptr, uvec + (u64)i * 8, 8) < 0) return -EFAULT;
        if (!ptr) return i;
        s64 len = strncpy_from_user(blob + *used, ptr, ARG_MAX - *used);
        if (len == -ENAMETOOLONG) return -E2BIG;
        if (len < 0) return (int)len;
        out[i] = blob + *used;
        *used += (u64)len + 1;
    }
    return -E2BIG;
}

int do_execve(struct trapframe *tf, const char *path, u64 argv, u64 envp) {
    char *blob = kmalloc(ARG_MAX);
    char *av[MAX_ARGS + 1], *ev[MAX_ARGS + 1];
    if (!blob) return -ENOMEM;
    u64 used = 0;
    int ac = copy_strvec(argv, av, MAX_ARGS, blob, &used);
    int ec = ac < 0 ? ac : copy_strvec(envp, ev, MAX_ARGS, blob, &used);
    if (ac >= 0 && ec >= 0 && ac == 0) { av[0] = (char *)path; ac = 1; }
    int r = ac < 0 ? ac : ec;
    if (r >= 0) r = load_image(cur, path, av, ac, ev, ec, tf);
    kfree(blob);
    return r;
}

int proc_spawn_init(const char *path) {
    struct proc *p = alloc_proc();
    if (!p) return -EAGAIN;
    p->ppid = 0; p->pgid = p->pid;
    int c = fs_lookup(0, "/root");
    p->cwd = c >= 0 ? c : 0;
    files_init_std(p);
    struct trapframe tf;
    char *av[1] = { (char *)path };
    char *ev[3] = { "PATH=/usr/local/bin:/usr/bin:/bin", "HOME=/root", "TERM=linux" };
    int r = load_image(p, path, av, 1, ev, 3, &tf);
    if (r < 0) { files_close_all(p); free_proc(p); return r; }
    setup_kstack(p, &tf);
    p->state = P_RUNNABLE;
    return 0;
}

/* ============================================================
 * fork / exit / wait
 * ============================================================ */
int do_fork(struct trapframe *tf) {
    struct proc *c = alloc_proc();
    if (!c) return -EAGAIN;
    c->cr3 = vm_clone(cur->cr3);
    if (!c->cr3) { free_proc(c); return -ENOMEM; }
    c->ppid = cur->pid; c->pgid = cur->pgid;
    c->cwd = cur->cwd;
    c->brk_start = cur->brk_start; c->brk = cur->brk;
    c->sig_mask = cur->sig_mask; c->cloexec = cur->cloexec; c->umask = cur->umask;
    memcpy(c->sigact, cur->sigact, sizeof c->sigact);
    memcpy(c->name, cur->name, sizeof c->name);
    files_dup_all(c, cur);
    setup_kstack(c, tf);
    c->state = P_RUNNABLE;
    return c->pid;
}

static void exit_common(int wstatus) __attribute__((noreturn));
static void exit_common(int wstatus) {
    struct proc *p = cur;
    if (p->pid == 1) {
        kmsg_enabled = 1;
        kpanic("init exited");
    }
    files_close_all(p);
    gfx_release(p->pid);
    pty_release(p->pid);
    write_cr3(kernel_cr3);
    vm_destroy(p->cr3);
    p->cr3 = 0;
    struct proc *init = find_pid(1);
    for (int i = 0; i < NPROC; i++) {                       /* orphans go to init */
        struct proc *q = &procs[i];
        if (q->state != P_UNUSED && q->ppid == p->pid) {
            q->ppid = 1;
            if (q->state == P_ZOMBIE && init) wakeup(init);
        }
    }
    p->exit_status = wstatus;
    p->state = P_ZOMBIE;
    struct proc *par = find_pid(p->ppid);
    if (par) { sig_send(par, 17); wakeup(par); }            /* SIGCHLD */
    switch_to(&p->ksp, sched_ksp);
    for (;;) __asm__ volatile("hlt");
}

void do_exit(int status) { exit_common((status & 0xFF) << 8); }

void do_exit_signal(int sig) {
    int core = sig == 3 || sig == 4 || sig == 6 || sig == 7 || sig == 8 || sig == 11;
    exit_common(sig | (core ? 0x80 : 0));
}

s64 do_wait4(int pid, u64 status_ptr, int options) {
    for (;;) {
        int have_child = 0;
        for (int i = 0; i < NPROC; i++) {
            struct proc *q = &procs[i];
            if (q->state == P_UNUSED || q->ppid != cur->pid) continue;
            if (pid > 0 && q->pid != pid) continue;
            if (pid == 0 && q->pgid != cur->pgid) continue;
            if (pid < -1 && q->pgid != -pid) continue;
            have_child = 1;
            if (q->state != P_ZOMBIE) continue;
            int rpid = q->pid, st = q->exit_status;
            if (status_ptr && copy_to_user(status_ptr, &st, 4) < 0) return -EFAULT;
            free_proc(q);
            return rpid;
        }
        if (!have_child) return -ECHILD;
        if (options & 1) return 0;                          /* WNOHANG */
        if (sig_interrupted()) return -EINTR;
        sleep_on(cur);
    }
}

/* ============================================================
 * signals
 * ============================================================ */
static int sig_default_ignored(int s) {
    /* CHLD, CONT, URG, WINCH; the stop signals too, since job control is not implemented */
    return s == 17 || s == 18 || s == 23 || s == 28 || (s >= 19 && s <= 22);
}

void sig_send(struct proc *p, int sig) {
    if (sig < 1 || sig > 31 || p->state == P_UNUSED || p->state == P_ZOMBIE) return;
    struct sigaction_k *a = &p->sigact[sig];
    if (sig != 9) {
        if (a->handler == 1) return;                        /* SIG_IGN */
        if (a->handler == 0 && sig_default_ignored(sig)) return;
    }
    p->sig_pending |= 1u << sig;
    if (p->state == P_SLEEPING) p->state = P_RUNNABLE;
}

void sig_send_pgrp(int pgid, int sig) {
    if (pgid <= 0) return;
    for (int i = 0; i < NPROC; i++)
        if (procs[i].pgid == pgid) sig_send(&procs[i], sig);
}

int sig_interrupted(void) {
    return (cur->sig_pending & ~cur->sig_mask) != 0;
}

struct sigframe {                                           /* pushed on the user stack */
    u64 ret;                                                /* -> restorer (rt_sigreturn) */
    struct trapframe saved;
    u64 mask;
};

void signals_deliver(struct trapframe *tf) {
    struct proc *p = cur;
    if (!p) return;
    for (;;) {
        u32 ready = p->sig_pending & ~p->sig_mask;
        if (!ready) return;
        int sig = __builtin_ctz(ready);
        p->sig_pending &= ~(1u << sig);
        struct sigaction_k *a = &p->sigact[sig];
        if (a->handler == 1) continue;
        if (a->handler == 0) {
            if (sig_default_ignored(sig)) continue;
            do_exit_signal(sig);
        }
        /* a blocking syscall that was interrupted restarts when SA_RESTART is set */
        if (tf->vec == 0x100 && (s64)tf->rax == -EINTR && (a->flags & 0x10000000UL)) {
            tf->rax = p->sysnr;
            tf->rip -= 2;                                   /* back onto the SYSCALL instruction */
        }
        u64 f = ((tf->rsp - 128 - sizeof(struct sigframe)) & ~15UL) - 8;
        struct sigframe fr;
        fr.ret = a->restorer;
        fr.saved = *tf;
        fr.mask = p->sig_mask;
        if (copy_to_user(f, &fr, sizeof fr) < 0) do_exit_signal(11);
        tf->rsp = f;
        tf->rip = a->handler;
        tf->rdi = (u64)sig; tf->rsi = 0; tf->rdx = 0;
        p->sig_mask |= a->mask;
        if (!(a->flags & 0x40000000UL)) p->sig_mask |= 1u << sig;   /* not SA_NODEFER */
        if (a->flags & 0x80000000UL) a->handler = 0;                /* SA_RESETHAND */
        return;
    }
}

s64 do_sigreturn(struct trapframe *tf) {
    struct sigframe fr;
    if (copy_from_user(&fr, tf->rsp - 8, sizeof fr) < 0) do_exit_signal(11);
    *tf = fr.saved;
    tf->cs = 0x23; tf->ss = 0x1B;
    tf->rflags = (fr.saved.rflags & 0xDD5) | 0x202;
    cur->sig_mask = (u32)fr.mask & ~(1u << 9);
    return (s64)tf->rax;
}

void proc_user_fault(struct trapframe *tf, const char *what) {
    int sig = 11;
    if (tf->vec == 0) sig = 8;
    else if (tf->vec == 6) sig = 4;
    else if (tf->vec == 3) sig = 5;
    kmsg_enabled = 1;
    color = 0x0C;
    puts("[pid "); put_dec((u64)cur->pid); puts(" "); puts(cur->name); puts("] ");
    puts(what);
    puts(" at rip="); put_hex(tf->rip);
    if (tf->vec == 14) { puts(" addr="); put_hex(read_cr2()); }
    puts("\n");
    color = 0x07;
    kmsg_enabled = 0;
    do_exit_signal(sig);
}
