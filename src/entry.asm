; entry.asm - kernel entry point (64-bit long mode, loaded at 0x10800)
BITS 64

section .text.entry
global _start
extern kmain
extern __bss_start
extern __bss_end

_start:
    cld
    mov rsp, 0x90000
    mov edi, __bss_start
    mov ecx, __bss_end
    sub ecx, edi
    xor eax, eax
    rep stosb
    call kmain
.hang:
    cli
    hlt
    jmp .hang
