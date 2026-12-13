#include <arch/gdt.h>

extern void gdt_load_asm(void);
extern void tss_load_asm(void);

void gdt_init(void)
{
    gdt_load_asm();
    tss_load_asm();
}
