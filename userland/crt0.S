    .section .text.start
    .globl _start
_start:
    xor %ebp, %ebp
    mov (%rsp), %rdi          /* argc */
    lea 8(%rsp), %rsi         /* argv */
    lea 16(%rsp,%rdi,8), %rdx /* envp */
    and $-16, %rsp
    movabs $__start_c, %rax
    call *%rax
    ud2
    .section .note.GNU-stack,"",@progbits
