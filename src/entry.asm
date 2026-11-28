; entry.asm - cekirdek giris noktasi (32-bit korumali mod, 0x10000)
BITS 32

section .text.entry
global _start
extern kmain
extern __bss_start
extern __bss_end

_start:
    cld
    ; .bss temizle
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
