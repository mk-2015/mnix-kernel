.section .bss
.align 16
stack_bottom:
    .skip 16384
stack_top:

.section .text.boot
.global _start
.type _start, @function
_start:
    cli
    cld
    lea stack_top(%rip), %rsp
    andq $-16, %rsp
    xorq %rbp, %rbp

    # Zero .bss using linker symbols
    lea __bss_start(%rip), %rdi
    lea __bss_end(%rip), %rcx
    subq %rdi, %rcx
    xorl %eax, %eax
    rep stosb

    call kmain

.hang:
    hlt
    jmp .hang