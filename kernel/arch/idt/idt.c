#include <mm/copy.h>
#include <smp/smp.h>
#include <arch/idt.h>
#include <arch/gdt.h>
#include <kpanic.h>
#include <printk.h>
#include <common.h>

struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t zero;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static struct idt_entry idt[256];
static struct idt_ptr idtr;

extern void isr0(void);  extern void isr1(void);  extern void isr2(void);  extern void isr3(void);
extern void isr4(void);  extern void isr5(void);  extern void isr6(void);  extern void isr7(void);
extern void isr8(void);  extern void isr9(void);  extern void isr10(void); extern void isr11(void);
extern void isr12(void); extern void isr13(void); extern void isr14(void); extern void isr15(void);
extern void isr16(void); extern void isr17(void); extern void isr18(void); extern void isr19(void);
extern void isr20(void); extern void isr21(void); extern void isr22(void); extern void isr23(void);
extern void isr24(void); extern void isr25(void); extern void isr26(void); extern void isr27(void);
extern void isr28(void); extern void isr29(void); extern void isr30(void); extern void isr31(void);

extern void irq0(void);  extern void irq1(void);  extern void irq2(void);  extern void irq3(void);
extern void irq4(void);  extern void irq5(void);  extern void irq6(void);  extern void irq7(void);
extern void irq8(void);  extern void irq9(void);  extern void irq10(void); extern void irq11(void);
extern void irq12(void); extern void irq13(void); extern void irq14(void); extern void irq15(void);

static const char *const exception_names[32] = {
    "Divide Error (#DE)", "Debug (#DB)", "Non-Maskable Interrupt (NMI)",
    "Breakpoint (#BP)", "Overflow (#OF)", "BOUND Range Exceeded (#BR)",
    "Invalid Opcode (#UD)", "Device Not Available (#NM)", "Double Fault (#DF)",
    "Coprocessor Segment Overrun", "Invalid TSS (#TS)", "Segment Not Present (#NP)",
    "Stack-Segment Fault (#SS)", "General Protection Fault (#GP)", "Page Fault (#PF)",
    "Reserved (15)", "x87 Floating-Point (#MF)", "Alignment Check (#AC)",
    "Machine Check (#MC)", "SIMD Floating-Point (#XM)", "Virtualization (#VE)",
    "Control Protection (#CP)", "Reserved (22)", "Reserved (23)",
    "Reserved (24)", "Reserved (25)", "Reserved (26)", "Reserved (27)",
    "Hypervisor Injection (#HV)", "VMM Communication (#VC)", "Security Exception (#SX)",
    "Reserved (31)"
};

extern const void *arch_ex_table_lookup_fixup(uint64_t rip);

static void idt_set_gate(uint8_t vec, void *handler, uint8_t ist, uint8_t flags)
{
    uint64_t addr = (uint64_t)handler;
    idt[vec].offset_low  = addr & 0xFFFF;
    idt[vec].selector    = GDT_KERNEL_CODE;
    idt[vec].ist         = ist & 0x7;
    idt[vec].type_attr   = flags;
    idt[vec].offset_mid  = (addr >> 16) & 0xFFFF;
    idt[vec].offset_high = (addr >> 32) & 0xFFFFFFFF;
    idt[vec].zero        = 0;
}

void interrupt_dispatch(struct interrupt_frame *frame)
{
    if (kpanic_in_progress() && smp_this_cpu_index() != kpanic_owner_cpu()) {
        for (;;) {
            disable_interrupts();
            halt();
        }
    }

    if (frame->int_no == 14) {
        uint64_t fixup = arch_ex_table_find_fixup(frame->rip);
        if (fixup != 0) {
            frame->rip = fixup;
            return;
        }
    }

    if (frame->int_no < 32) {
        bool from_user = (frame->cs & 3) == 3;
        panic(frame, "CPU Exception %llu: %s (%s)",
              (unsigned long long)frame->int_no,
              exception_names[frame->int_no],
              from_user ? "User Mode" : "Kernel Mode");
    } else if (frame->int_no >= 32 && frame->int_no <= 47) {
        uint8_t irq = (uint8_t)(frame->int_no - 32);
        if (irq >= 8) {
            outb(0xA0, 0x20);
        }
        outb(0x20, 0x20);
    }
}


void idt_init(void)
{
    void *stubs[32] = {
        isr0,  isr1,  isr2,  isr3,  isr4,  isr5,  isr6,  isr7,
        isr8,  isr9,  isr10, isr11, isr12, isr13, isr14, isr15,
        isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23,
        isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
    };

    for (uint8_t i = 0; i < 32; i++) {
        uint8_t ist = (i == 8) ? 1 : 0; /* Use IST1 for Double Fault (#DF) */
        idt_set_gate(i, stubs[i], ist, 0x8E);
    }

    void *irq_stubs[16] = {
        irq0, irq1, irq2, irq3, irq4, irq5, irq6, irq7,
        irq8, irq9, irq10, irq11, irq12, irq13, irq14, irq15
    };

    for (uint8_t i = 0; i < 16; i++) {
        idt_set_gate(32 + i, irq_stubs[i], 0, 0x8E);
    }

    idtr.limit = sizeof(idt) - 1;
    idtr.base  = (uint64_t)&idt[0];
    __asm__ volatile("lidt %0" : : "m"(idtr));
}
