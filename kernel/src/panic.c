#include <common.h>
#include <tty/tty.h>
#include <smp/smp.h>
#include <acpi/main.h>
#include <mm/vmm.h>
#include <stdarg.h>
#include <kpanic.h>

extern uint64_t hhdm;

#ifndef LAPIC_DEFAULT_PHYS_BASE
#define LAPIC_DEFAULT_PHYS_BASE 0xFEE00000ULL
#endif

#ifndef LAPIC_MMIO_MAP_SIZE
#define LAPIC_MMIO_MAP_SIZE 0x1000ULL
#endif

#define LAPIC_ICR_LOW                     0x300U
#define LAPIC_ICR_HIGH                    0x310U
#define LAPIC_ICR_DELIV_NMI               (4U << 8)
#define LAPIC_ICR_SHORTHAND_ALL_EXCL_SELF (3U << 18)
#define LAPIC_ICR_BUSY_BIT                (1U << 12)

static volatile uint32_t g_panic_owner  = UINT32_MAX;
static volatile bool     g_panic_active = false;

static uint32_t panic_this_cpu(void)
{
    return smp_this_cpu_index();
}

static void panic_halt_forever(void)
{
    for (;;) {
        disable_interrupts();
        halt();
    }
}

static volatile uint32_t *panic_get_lapic_icr_low(void)
{
    uint64_t lapic_phys = LAPIC_DEFAULT_PHYS_BASE;

    ACPI_TABLE_MADT *madt = g_acpi_tables.madt;
    if (!madt) {
        ACPI_TABLE_HEADER *hdr = acpi_find_table("APIC", 0);
        if (hdr) {
            madt = (ACPI_TABLE_MADT *)hdr;
        }
    }

    if (madt && madt->Address != 0ULL) {
        lapic_phys = madt->Address;
    }

    uint64_t hhdm_base = __atomic_load_n(&hhdm, __ATOMIC_ACQUIRE);
    if (hhdm_base == 0ULL) {
        return NULL;
    }

    uint64_t page_phys = lapic_phys & ~0xFFFULL;
    uint64_t page_off  = lapic_phys & 0xFFFULL;

    if (!vmm_ensure_hhdm_mapped(page_phys, LAPIC_MMIO_MAP_SIZE)) {
        return NULL;
    }

    uintptr_t base = (uintptr_t)(hhdm_base + page_phys + page_off);
    return (volatile uint32_t *)(base + LAPIC_ICR_LOW);
}

static void panic_send_nmi_all_others(void)
{
    if (smp_online_count() <= 1) {
        return;
    }

    volatile uint32_t *icr_low = panic_get_lapic_icr_low();
    if (!icr_low) {
        return;
    }

    while ((*icr_low & LAPIC_ICR_BUSY_BIT) != 0U) {
        __asm__ volatile("pause");
    }

    *icr_low = LAPIC_ICR_DELIV_NMI | LAPIC_ICR_SHORTHAND_ALL_EXCL_SELF;

    while ((*icr_low & LAPIC_ICR_BUSY_BIT) != 0U) {
        __asm__ volatile("pause");
    }
}

bool kpanic_in_progress(void)
{
    return __atomic_load_n(&g_panic_active, __ATOMIC_ACQUIRE);
}

uint32_t kpanic_owner_cpu(void)
{
    return __atomic_load_n(&g_panic_owner, __ATOMIC_ACQUIRE);
}

void kpanic_stop_if_remote(void)
{
    if (kpanic_in_progress() && panic_this_cpu() != kpanic_owner_cpu()) {
        panic_halt_forever();
    }
}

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

    uint32_t self_cpu = panic_this_cpu();
    uint32_t prev_owner = __atomic_exchange_n(&g_panic_owner, self_cpu, __ATOMIC_ACQ_REL);
    if (prev_owner != UINT32_MAX && prev_owner != self_cpu) {
        panic_halt_forever();
    }

    __atomic_store_n(&g_panic_active, true, __ATOMIC_RELEASE);
    panic_send_nmi_all_others();

    tty_write(TTY_CURRENT, "\033[97;41m");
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

    panic_halt_forever();
}