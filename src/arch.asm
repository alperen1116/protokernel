; arch.asm - CPU entry points: interrupt/exception stubs, SYSCALL entry, context switch
;
; Every entry builds the same `struct trapframe` (see kernel.h) on the kernel stack and
; calls trap_handler(); trap_return pops it and returns with IRETQ.
BITS 64
default rel

section .text

global load_gdt, load_idt, load_tr
global switch_to, trap_return, syscall_entry, isr_table
extern trap_handler
extern cur_kstack_top

load_gdt:                       ; rdi -> {u16 limit; u64 base}
    lgdt [rdi]
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor eax, eax
    mov fs, ax
    mov gs, ax
    push qword 0x08
    lea rax, [rel .reload]
    push rax
    retfq                       ; reload CS
.reload:
    ret

load_idt:                       ; rdi -> {u16 limit; u64 base}
    lidt [rdi]
    ret

load_tr:
    mov ax, 0x28
    ltr ax
    ret

; ---------------- exception / IRQ stubs ----------------
%macro ISR_NOERR 1
isr%1:
    push qword 0                ; fake error code
    push qword %1               ; vector
    jmp isr_common
%endmacro

%macro ISR_ERR 1
isr%1:
    push qword %1               ; the CPU already pushed the error code
    jmp isr_common
%endmacro

ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_ERR   21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_ERR   29
ISR_ERR   30
ISR_NOERR 31
%assign i 32
%rep 16
ISR_NOERR i
%assign i i+1
%endrep

isr_common:
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    mov rdi, rsp
    cld
    call trap_handler
trap_return:
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    add rsp, 16                 ; vector + error code
    iretq

; ---------------- SYSCALL entry ----------------
; CPU state on entry: RCX = user RIP, R11 = user RFLAGS, RSP still the user stack,
; interrupts masked (SFMASK). Single CPU: the user RSP is parked in a global.
syscall_entry:
    mov [rel user_rsp_save], rsp
    mov rsp, [rel cur_kstack_top]
    push qword 0x1B             ; SS  (user data, RPL 3)
    push qword [rel user_rsp_save]
    push r11                    ; RFLAGS
    push qword 0x23             ; CS  (user code, RPL 3)
    push rcx                    ; RIP
    push qword 0                ; error code
    push qword 0x100            ; vector 0x100 = system call
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    mov rdi, rsp
    cld
    call trap_handler
    jmp trap_return

; ---------------- context switch ----------------
; void switch_to(u64 *old_ksp, u64 new_ksp)
switch_to:
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15
    mov [rdi], rsp
    mov rsp, rsi
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret

section .rodata
align 8
isr_table:
%assign i 0
%rep 48
    dq isr %+ i
%assign i i+1
%endrep

section .bss
align 8
user_rsp_save: resq 1
