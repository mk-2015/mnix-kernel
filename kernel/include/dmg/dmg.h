#pragma once

#include <common.h>

#define DMG_MAX_SUBSYSTEMS 64

enum dmg_subsystem_prio {
    DMG_PRIO_TTY     = 0, /* TTY */
    DMG_PRIO_EARLY   = 1, /* Serial, early debug sinks */
    DMG_PRIO_CONSOLE = 2, /* Framebuffer / display */
    DMG_PRIO_CORE    = 3, /* Interrupts, timers, ACPI */
    DMG_PRIO_BUS     = 4, /* PCI, storage, input */
    DMG_PRIO_COUNT   = 5
};

struct __attribute__((aligned(16))) dmg_subsystem {
    const char *name;
    enum dmg_subsystem_prio priority;
    bool early_boot;
    uint8_t _pad[3];
    int (*init)(void);
    int (*probe)(void);
    bool detected;
    bool loaded;
    uint8_t _pad2[2];
    int last_rc;
    uint8_t _pad3[4];
};

#define DMG_DEFINE_SUBSYSTEM(_sym, _name, _prio, _early, _init_fn, _probe_fn) \
    __attribute__((used, section(".driver_subsystems"))) \
    static struct dmg_subsystem _sym = { \
        .name = (_name), \
        .priority = (_prio), \
        .early_boot = (_early), \
        .init = (_init_fn), \
        .probe = (_probe_fn), \
        .detected = false, \
        .loaded = false, \
        .last_rc = 0 \
    }

void dmg_init(void);
size_t dmg_detect_subsystems(void);
int dmg_load_early_drivers(void);
int dmg_load_subsystem_drivers(void);
int dmg_load_priority(enum dmg_subsystem_prio priority);
size_t dmg_subsystem_count(void);
const struct dmg_subsystem *dmg_get_subsystem(size_t index);