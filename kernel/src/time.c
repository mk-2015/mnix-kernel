#include <time.h>
#include <printk.h>

static const struct timer_source *g_active_timer = NULL;
static uint64_t g_boot_fallback_ns = 1ULL;

static uint64_t fallback_read_ns(void)
{
    return g_boot_fallback_ns++;
}

static uint64_t fallback_read_ticks(void)
{
    return g_boot_fallback_ns;
}

static const struct timer_source g_fallback_source = {
    .name       = "fallback",
    .rating     = TIMER_RATING_FALLBACK,
    .read_ns    = fallback_read_ns,
    .read_ticks = fallback_read_ticks
};

void timer_core_init(void)
{
    if (!g_active_timer) {
        g_active_timer = &g_fallback_source;
    }
}

bool timer_register(const struct timer_source *src)
{
    if (!src || !src->read_ns) {
        return false;
    }

    if (!g_active_timer) {
        timer_core_init();
    }

    if (src->rating > g_active_timer->rating) {
        g_active_timer = src;
        kprintf(INFO, "timer: selected '%s' (rating=%d)\n",
                src->name ? src->name : "unnamed", src->rating);
    }

    return true;
}

bool timer_driver_register(const struct timer_source *src)
{
    return timer_register(src);
}

uint64_t timer_now_ns(void)
{
    if (!g_active_timer) {
        timer_core_init();
    }

    uint64_t ns = g_active_timer->read_ns();
    return (ns > 0ULL) ? ns : 1ULL;
}

uint64_t timer_read_ticks(void)
{
    if (!g_active_timer) {
        timer_core_init();
    }

    if (g_active_timer->read_ticks) {
        return g_active_timer->read_ticks();
    }

    return timer_now_ns();
}

const char *timer_active_name(void)
{
    if (!g_active_timer || !g_active_timer->name) {
        return "none";
    }
    return g_active_timer->name;
}