#include <dmg/dmg.h>
#include <time.h>

extern void pm_timer_init_late(void);

static int timer_early_init(void)
{
    timer_core_init();
    return 0;
}

static int timer_early_probe(void)
{
    tsc_timer_init_early();
    return 0;
}

static int timer_late_init(void)
{
    return 0;
}

static int timer_late_probe(void)
{
    pm_timer_init_late();
    hpet_timer_init_late();
    tsc_timer_init_late();
    return 0;
}

DMG_DEFINE_SUBSYSTEM(g_timer_subsys_early,
                     "timer-early",
                     DMG_PRIO_CORE,
                     true,
                     timer_early_init,
                     timer_early_probe);

DMG_DEFINE_SUBSYSTEM(g_timer_subsys_late,
                     "timer-late",
                     DMG_PRIO_CORE,
                     false,
                     timer_late_init,
                     timer_late_probe);