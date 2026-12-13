.section .text
.globl task_switch_arch
.type task_switch_arch, @function

/* void task_switch_arch(task_t *prev, task_t *next)
 * rdi = prev
 * rsi = next
 */
task_switch_arch:
    push %rbp
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15

    mov %rsp, 32(%rdi)     /* prev->rsp = current RSP */
    mov 32(%rsi), %rsp     /* RSP = next->rsp */

    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    pop %rbp
    ret