#include <common.h>
#include <tty/tty.h>
#include <stdarg.h>
#include <kpanic.h>

static void panic_dump_frame(const struct interrupt_frame *frame)
{
    if (!frame) {
        return;
    }

    tty_write(TTY_CURRENT, "\n--- [ CPU Register Dump ] ---\n");
    tty_write(TTY_CURRENT, "INT=0x%llx  ERR=0x%llx  CR2=0x%llx\n",
              (unsigned long long)frame->int_no,
              (unsigned long long)frame->err_code,
              (unsigned long long)(frame->int_no == 14 ? read_cr2() : 0));
    tty_write(TTY_CURRENT, "RIP=0x%llx  CS =0x%llx  RFLAGS=0x%llx\n",
              (unsigned long long)frame->rip,
              (unsigned long long)frame->cs,
              (unsigned long long)frame->rflags);
    tty_write(TTY_CURRENT, "RSP=0x%llx  SS =0x%llx\n",
              (unsigned long long)frame->rsp,
              (unsigned long long)frame->ss);
    tty_write(TTY_CURRENT, "RAX=0x%llx  RBX=0x%llx  RCX=0x%llx\n",
              (unsigned long long)frame->rax,
              (unsigned long long)frame->rbx,
              (unsigned long long)frame->rcx);
    tty_write(TTY_CURRENT, "RDX=0x%llx  RSI=0x%llx  RDI=0x%llx\n",
              (unsigned long long)frame->rdx,
              (unsigned long long)frame->rsi,
              (unsigned long long)frame->rdi);
    tty_write(TTY_CURRENT, "RBP=0x%llx  R8 =0x%llx  R9 =0x%llx\n",
              (unsigned long long)frame->rbp,
              (unsigned long long)frame->r8,
              (unsigned long long)frame->r9);
    tty_write(TTY_CURRENT, "R10=0x%llx  R11=0x%llx  R12=0x%llx\n",
              (unsigned long long)frame->r10,
              (unsigned long long)frame->r11,
              (unsigned long long)frame->r12);
    tty_write(TTY_CURRENT, "R13=0x%llx  R14=0x%llx  R15=0x%llx\n",
              (unsigned long long)frame->r13,
              (unsigned long long)frame->r14,
              (unsigned long long)frame->r15);
}

#ifdef __DEBUG__
#define TTY_HARD_LIMIT 512

extern struct tty *tty_table[TTY_HARD_LIMIT];
extern size_t tty_max;
extern size_t tty_active;
extern bool tty_initialized;
#endif

void kpanic(const char *file, int line, const struct interrupt_frame *frame, const char *fmt, ...)
{
    disable_interrupts();
    tty_write(TTY_CURRENT, "\033[0m");
    tty_clear();

#ifdef __DEBUG__
    outb(0x3F8, 'P');
    outb(0x3F8, '\r');
    outb(0x3F8, '\n');
    outb(0x3F8, tty_initialized ? 'T' : ';');
    outb(0x3F8, (uint8_t)(tty_active + '0'));
    outb(0x3F8, '\r');
    outb(0x3F8, '\n');

    size_t limit = (tty_max > 0 && tty_max <= TTY_HARD_LIMIT) ? tty_max : TTY_DEFAULT_MAX;
    for (size_t i = 0; i < limit; i++) {
        const struct tty *cur = tty_table[i];
        if (!cur) {
            continue;
        }
        outb(0x3F8, (uint8_t)(cur->id + '0'));
        outb(0x3F8, '\r');
        outb(0x3F8, '\n');
        for (size_t j = 0; cur->name && cur->name[j] != '\0' && j < 2048; j++) {
            outb(0x3F8, (uint8_t)cur->name[j]);
        }
        outb(0x3F8, '\r');
        outb(0x3F8, '\n');
    }
#endif

    tty_write(TTY_CURRENT, "\033[31m");
    tty_write(TTY_CURRENT, "Kernel Panic!\n");
    tty_write(TTY_CURRENT, "Debugging: %s:%d\n\n", file, line);

    tty_write(TTY_CURRENT, "--- [ ");
    va_list args;
    va_start(args, fmt);
    tty_vwrite(TTY_CURRENT, fmt, args);
    va_end(args);
    tty_write(TTY_CURRENT, " ] ---\n");

    panic_dump_frame(frame);

    tty_write(TTY_CURRENT, "\nKernel exited with code: -1\n");
    tty_write(TTY_CURRENT, "\033[0m");

    for (;;) {
        halt();
    }
}