.code64

.section .bss
.align 16
df_stack_bottom:
    .skip 4096
df_stack_top:

.align 16
tss:
    .skip 104
tss_end:

.section .data
.align 16
gdt:
    .quad 0x0000000000000000          /* 0x00: Null descriptor */
    .quad 0x00209A0000000000          /* 0x08: Kernel Code 64-bit (L=1, P=1, DPL=0, RX) */
    .quad 0x0000920000000000          /* 0x10: Kernel Data 64-bit (P=1, DPL=0, RW) */
    .quad 0x0000F20000000000          /* 0x18: User Data 64-bit   (P=1, DPL=3, RW) */
    .quad 0x0020FA0000000000          /* 0x20: User Code 64-bit   (L=1, P=1, DPL=3, RX) */
tss_descriptor:
    .quad 0                           /* 0x28: 64-bit TSS descriptor (16 bytes) */
    .quad 0
gdt_end:

gdt_ptr:
    .word gdt_end - gdt - 1
    .quad gdt

.section .text
.global gdt_load_asm
.type gdt_load_asm, @function
gdt_load_asm:
    lgdt gdt_ptr(%rip)

    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss

    popq %rdi
    pushq $0x08
    pushq %rdi
    lretq

.global tss_load_asm
.type tss_load_asm, @function
tss_load_asm:
    /* Point IST1 (TSS offset +36) to dedicated Double Fault stack */
    leaq df_stack_top(%rip), %rax
    movq %rax, tss+36(%rip)

    /* Build 16-byte 64-bit TSS descriptor inside GDT */
    movw $(tss_end - tss - 1), %ax
    movw %ax, tss_descriptor(%rip)

    leaq tss(%rip), %rax
    movw %ax, tss_descriptor+2(%rip)
    shrq $16, %rax
    movb %al, tss_descriptor+4(%rip)
    movb $0b10001001, tss_descriptor+5(%rip) /* Present, DPL=0, Type=0x9 (64-bit TSS) */
    movb $0, tss_descriptor+6(%rip)
    shrq $8, %rax
    movb %al, tss_descriptor+7(%rip)
    shrq $8, %rax
    movl %eax, tss_descriptor+8(%rip)
    movl $0, tss_descriptor+12(%rip)

    movw $0x28, %ax
    ltr %ax
    ret

.global tss_set_rsp0
.type tss_set_rsp0, @function
tss_set_rsp0:
    movq %rdi, tss+4(%rip)
    ret
