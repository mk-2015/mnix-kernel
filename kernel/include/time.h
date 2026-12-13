#pragma once

#include <common.h>

enum timer_rating {
    TIMER_RATING_FALLBACK = 1,
    TIMER_RATING_ACPI_PM  = 100,
    TIMER_RATING_HPET     = 200,
    TIMER_RATING_TSC      = 300
};

struct timer_source {
    const char *name;
    int         rating;
    uint64_t  (*read_ns)(void);
    uint64_t  (*read_ticks)(void);
};

/* Core timekeeping registry & query API */
void        timer_core_init(void);
bool        timer_register(const struct timer_source *src);
uint64_t    timer_now_ns(void);
uint64_t    timer_read_ticks(void);
const char *timer_active_name(void);

/* Bridge used by drivers/timer/subsystem.c and timer drivers */
bool        timer_driver_register(const struct timer_source *src);

/* Backend entry points called during early / late DMG probe */
void        pm_timer_init_early(void);
void        hpet_timer_init_late(void);
void        tsc_timer_init_early(void);
void        tsc_timer_init_late(void);