/* arch.c - GDT, TSS, IDT, PIC, PIT, SYSCALL setup and the trap dispatcher */
#include "kernel.h"

extern void load_gdt(void *gdtr);
extern void load_idt(void *idtr);
extern void load_tr(void);
extern u64 isr_table[48];
extern void syscall_entry(void);

u64 cur_kstack_top;
volatile u64 ticks;

struct tss {
    u32 res0;
    u64 rsp0, rsp1, rsp2;
    u64 res1;
    u64 ist[7];
    u64 res2;
    u16 res3, iopb;
} __attribute__((packed));

struct dtr { u16 limit; u64 base; } __attribute__((packed));

struct idt_entry {
    u16 lo, sel;
    u8  ist, attr;
    u16 mid;
    u32 hi, zero;
} __attribute__((packed));

static struct tss tss;
static u64 gdt[7];
static struct idt_entry idt[256];

void set_kernel_stack(u64 top) {
    tss.rsp0 = top;
    cur_kstack_top = top;
}

static void idt_set(int v, u64 handler) {
    idt[v].lo   = (u16)(handler & 0xFFFF);
    idt[v].sel  = 0x08;
    idt[v].ist  = 0;
    idt[v].attr = 0x8E;                     /* present, DPL 0, interrupt gate */
    idt[v].mid  = (u16)((handler >> 16) & 0xFFFF);
    idt[v].hi   = (u32)(handler >> 32);
    idt[v].zero = 0;
}

static inline void wrmsr(u32 msr, u64 v) {
    __asm__ volatile("wrmsr" : : "c"(msr), "a"((u32)v), "d"((u32)(v >> 32)));
}
static inline u64 rdmsr(u32 msr) {
    u32 lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((u64)hi << 32) | lo;
}

static void io_wait(void) { outb(0x80, 0); }

static void pic_init(void) {
    outb(0x20, 0x11); io_wait();            /* ICW1: init, expect ICW4 */
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait();            /* master vectors 0x20-0x27 */
    outb(0xA1, 0x28); io_wait();            /* slave vectors  0x28-0x2F */
    outb(0x21, 0x04); io_wait();
    outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait();
    outb(0xA1, 0x01); io_wait();
    outb(0x21, 0xF8);                       /* unmask IRQ0 (timer) and IRQ1 (keyboard) */
    outb(0xA1, 0xEF);
}

static void pit_init(void) {
    u32 div = 1193182 / HZ;
    outb(0x43, 0x36);                       /* channel 0, lobyte/hibyte, rate generator */
    outb(0x40, (u8)(div & 0xFF));
    outb(0x40, (u8)(div >> 8));
}

void arch_init(void) {
    /* GDT: null, kernel code, kernel data, user data, user code, TSS (2 slots) */
    gdt[0] = 0;
    gdt[1] = 0x00AF9A000000FFFFUL;          /* 0x08 kernel code (64-bit) */
    gdt[2] = 0x00CF92000000FFFFUL;          /* 0x10 kernel data */
    gdt[3] = 0x00CFF2000000FFFFUL;          /* 0x18 user data  (selector 0x1B) */
    gdt[4] = 0x00AFFA000000FFFFUL;          /* 0x20 user code  (selector 0x23) */
    u64 base = (u64)&tss, limit = sizeof tss - 1;
    gdt[5] = (limit & 0xFFFF) | ((base & 0xFFFFFF) << 16) | (0x89UL << 40) |
             (((limit >> 16) & 0xF) << 48) | (((base >> 24) & 0xFF) << 56);
    gdt[6] = base >> 32;
    tss.iopb = sizeof tss;

    struct dtr g = { sizeof gdt - 1, (u64)gdt };
    load_gdt(&g);
    load_tr();

    for (int v = 0; v < 48; v++) idt_set(v, isr_table[v]);
    struct dtr i = { sizeof idt - 1, (u64)idt };
    load_idt(&i);

    pic_init();
    pit_init();

    /* SYSCALL/SYSRET: EFER.SCE, STAR (kernel CS 0x08, user base 0x10), LSTAR, SFMASK */
    wrmsr(0xC0000080, rdmsr(0xC0000080) | 1);
    wrmsr(0xC0000081, (0x10UL << 48) | (0x08UL << 32));
    wrmsr(0xC0000082, (u64)syscall_entry);
    wrmsr(0xC0000084, 0x700);               /* clear TF, IF, DF on entry */
}

/* ---------- traps ---------- */
static const char *exc_names[32] = {
    "divide error", "debug", "NMI", "breakpoint", "overflow", "bound range",
    "invalid opcode", "device not available", "double fault", "coprocessor overrun",
    "invalid TSS", "segment not present", "stack fault", "general protection fault",
    "page fault", "reserved", "x87 FPU error", "alignment check", "machine check",
    "SIMD FP exception", "virtualization", "reserved", "reserved", "reserved",
    "reserved", "reserved", "reserved", "reserved", "reserved", "reserved",
    "security", "reserved"
};

static void kernel_exception(struct trapframe *tf) {
    color = 0x0C;
    puts("\n*** KERNEL PANIC: ");
    puts(exc_names[tf->vec & 31]);
    color = 0x07;
    puts("\nvector="); put_dec(tf->vec);
    puts(" err="); put_hex(tf->err);
    puts(" rip="); put_hex(tf->rip);
    if (tf->vec == 14) { puts(" cr2="); put_hex(read_cr2()); }
    puts("\nrsp="); put_hex(tf->rsp);
    puts(" rax="); put_hex(tf->rax);
    puts(" rbx="); put_hex(tf->rbx);
    puts(" rcx="); put_hex(tf->rcx);
    puts("\nrdx="); put_hex(tf->rdx);
    puts(" rsi="); put_hex(tf->rsi);
    puts(" rdi="); put_hex(tf->rdi);
    puts("\n");
    for (;;) __asm__ volatile("cli; hlt");
}

void trap_handler(struct trapframe *tf) {
    u64 v = tf->vec;
    int from_user = (tf->cs & 3) == 3;

    if (v < 32) {
        if (v == 14 && from_user && user_page_fault(read_cr2())) {
            /* demand-paged stack/heap page was mapped: retry the instruction */
        } else if (from_user) {
            proc_user_fault(tf, exc_names[v]);      /* does not return */
        } else {
            kernel_exception(tf);
        }
    } else if (v < 48) {
        int irq = (int)v - 32;
        if (irq == 0) { ticks++; usb_poll(); net_poll(); }
        else if (irq == 1) kbd_irq();
        else if (irq == 12) mouse_irq();
        if (irq >= 8) outb(0xA0, 0x20);
        outb(0x20, 0x20);                           /* end of interrupt */
        if (irq == 0) timer_tick(tf);
    } else if (v == 0x100) {
        tf->rax = (u64)syscall_dispatch(tf);
    }

    if ((tf->cs & 3) == 3) signals_deliver(tf);
}

/* Page Attribute Table: make PAT entry 1 (selected by the PWT bit alone) "write-combining".
 * The framebuffer is mapped like that for graphical programs: uncached writes are many times slower. */
int pat_wc;
void pat_init(void) {
    u32 eax = 1, ebx, ecx = 0, edx;
    __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(edx));
    if (!(edx & (1u << 16))) return;                    /* no PAT */
    wrmsr(0x277, 0x0007040600070106UL);                 /* PA0 WB, PA1 WC, PA2 UC-, PA3 UC; PA4..7 as default */
    pat_wc = 1;
}
