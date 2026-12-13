#include <serial/serial.h>
#include <dmg/dmg.h>

/* Linker symbol defined in kernel.ld */
extern void (*const __serial_probe_start[])(void);
extern void (*const __serial_probe_end[])(void);

void serial_probe_all(void)
{
    for (void (*const *probe)(void) = __serial_probe_start; probe < __serial_probe_end; probe++) {
        (*probe)();
    }
}

/* In serial/serial_probe.c */
static int serial_subsystem_probe(void)
{
    serial_probe_all();
    return 0;
}

DMG_DEFINE_SUBSYSTEM(serial_subsys, "serial", DMG_PRIO_EARLY, true, NULL, serial_subsystem_probe);