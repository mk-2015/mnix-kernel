.global kthread_context_switch
.type kthread_context_switch, @function
kthread_context_switch:
    # Save callee-saved registers onto current stack
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15

    # Save current RSP into *rdi (prev->rsp)
    movq %rsp, (%rdi)

    # Switch to next thread's stack (rsi = next->rsp)
    movq %rsi, %rsp

    # Restore next thread's callee-saved registers
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp

    # Pop next thread's RIP and jump to it
    ret