#include <time.h>
#include <printk.h>

#define CPUID_FEAT_EDX_TSC           (1U << 4)
#define CPUID_EXT7_EDX_INVARIANT_TSC (1U << 8)
#define TSC_CALIBRATE_TARGET_NS      10000000ULL /* 10 ms */
#define NS_PER_SEC                   1000000000ULL

static uint64_t g_tsc_hz = 0;
static uint64_t g_tsc_base = 0;
static bool     g_tsc_calibrated = false;

static inline void cpuid_leaf(uint32_t leaf, uint32_t subleaf,
                              uint32_t *eax, uint32_t *ebx,
                              uint32_t *ecx, uint32_t *edx)
{
    __asm__ volatile("cpuid"
                     : "=a"(*eax), "=b"(*ebx), "=c"(*ecx), "=d"(*edx)
                     : "a"(leaf), "c"(subleaf));
}

static inline uint64_t tsc_rdtsc_raw(void)
{
    uint32_t lo = 0, hi = 0;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | (uint64_t)lo;
}

static bool tsc_has_support(void)
{
    uint32_t eax = 0, ebx = 0, ecx = 0, edx = 0;
    cpuid_leaf(0x01U, 0U, &eax, &ebx, &ecx, &edx);
    if ((edx & CPUID_FEAT_EDX_TSC) == 0) {
        return false;
    }

    uint32_t max_ext = 0;
    cpuid_leaf(0x80000000U, 0U, &max_ext, &ebx, &ecx, &edx);
    if (max_ext < 0x80000007U) {
        return false;
    }

    cpuid_leaf(0x80000007U, 0U, &eax, &ebx, &ecx, &edx);
    return (edx & CPUID_EXT7_EDX_INVARIANT_TSC) != 0;
}

static uint64_t tsc_read_ticks(void)
{
    uint64_t now = tsc_rdtsc_raw();
    return (now >= g_tsc_base) ? (now - g_tsc_base) : 0ULL;
}

static uint64_t tsc_read_ns(void)
{
    if (!g_tsc_calibrated || g_tsc_hz == 0) {
        return 0ULL;
    }

    uint64_t ticks = tsc_read_ticks();
    __uint128_t ns = (__uint128_t)ticks * (__uint128_t)NS_PER_SEC;
    return (uint64_t)(ns / (__uint128_t)g_tsc_hz);
}

static const struct timer_source g_tsc_source = {
    .name       = "tsc",
    .rating     = TIMER_RATING_TSC,
    .read_ns    = tsc_read_ns,
    .read_ticks = tsc_read_ticks
};

void tsc_timer_init_early(void)
{
    /* Nothing active until calibrated against a reference timer in late DMG */
}

void tsc_timer_init_late(void)
{
    if (!tsc_has_support()) {
        return;
    }

    /* Reference timer (HPET or ACPI PM) is already active at this point */
    uint64_t ref_start_ns = timer_now_ns();
    uint64_t tsc_start = tsc_rdtsc_raw();

    while ((timer_now_ns() - ref_start_ns) < TSC_CALIBRATE_TARGET_NS) {
        __asm__ volatile("pause");
    }

    uint64_t elapsed_ns = timer_now_ns() - ref_start_ns;
    uint64_t tsc_end = tsc_rdtsc_raw();

    if (elapsed_ns == 0 || tsc_end <= tsc_start) {
        return;
    }

    uint64_t delta_ticks = tsc_end - tsc_start;
    __uint128_t hz = (__uint128_t)delta_ticks * (__uint128_t)NS_PER_SEC;
    g_tsc_hz = (uint64_t)(hz / (__uint128_t)elapsed_ns);
    g_tsc_base = tsc_start;
    g_tsc_calibrated = (g_tsc_hz > 0);

    if (g_tsc_calibrated) {
        kprintf(INFO, "tsc: calibrated freq=%llu Hz\n", (unsigned long long)g_tsc_hz);
        timer_driver_register(&g_tsc_source);
    }
}