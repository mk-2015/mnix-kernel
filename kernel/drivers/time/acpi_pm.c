#include <time.h>
#include <acpi.h>
#include <acpi/main.h>
#include <printk.h>

#define ACPI_PM_FREQ_HZ       3579545ULL
#define NS_PER_SEC            1000000000ULL
#define PM_MASK_24BIT         0x00FFFFFFULL
#define PM_MASK_32BIT         0xFFFFFFFFULL

/* FADT offsets & flags when ACPI_TABLE_FADT isn't directly included */
#define FADT_OFF_PM_TMR_BLK   0x4CU
#define FADT_OFF_PM_TMR_LEN   0x5BU
#define FADT_OFF_FLAGS        0x70U
#define FADT_MIN_LEN_FLAGS    (FADT_OFF_FLAGS + 4U)
#define FADT_FLAG_TMR_VAL_EXT (1U << 8)

static uint16_t g_pm_port = 0;
static uint64_t g_pm_mask = PM_MASK_24BIT;
static uint64_t g_pm_last_raw = 0;
static uint64_t g_pm_accum_ticks = 0;
static bool     g_pm_ready = false;

static inline uint32_t io_in32(uint16_t port)
{
    uint32_t val = 0;
    __asm__ volatile("inl %1, %0"
                     : "=a"(val)
                     : "Nd"(port));
    return val;
}

static inline uint32_t read_u32_le(const uint8_t *base, size_t off)
{
    return (uint32_t)base[off] |
           ((uint32_t)base[off + 1] << 8) |
           ((uint32_t)base[off + 2] << 16) |
           ((uint32_t)base[off + 3] << 24);
}

static const ACPI_TABLE_HEADER *acpi_get_fadt(void)
{
    ACPI_TABLE_HEADER *hdr = acpi_find_table(ACPI_SIG_FADT, 0);
    if (!hdr) {
        hdr = acpi_find_table("FACP", 0);
    }
    if (!hdr || hdr->Length < (FADT_OFF_PM_TMR_LEN + 1U)) {
        return NULL;
    }
    return hdr;
}

uint32_t acpi_pm_get_port(void)
{
    const ACPI_TABLE_HEADER *fadt = acpi_get_fadt();
    if (!fadt) {
        return 0U;
    }

    const uint8_t *raw = (const uint8_t *)fadt;
    uint8_t tmr_len = raw[FADT_OFF_PM_TMR_LEN];
    if (tmr_len != 4U) {
        return 0U;
    }

    uint32_t port = read_u32_le(raw, FADT_OFF_PM_TMR_BLK);
    if (port == 0U || port > 0xFFFFU) {
        return 0U;
    }

    return port;
}

bool acpi_pm_is_32bit(void)
{
    const ACPI_TABLE_HEADER *fadt = acpi_get_fadt();
    if (!fadt || fadt->Length < FADT_MIN_LEN_FLAGS) {
        return false;
    }

    const uint8_t *raw = (const uint8_t *)fadt;
    uint32_t flags = read_u32_le(raw, FADT_OFF_FLAGS);
    return (flags & FADT_FLAG_TMR_VAL_EXT) != 0U;
}

static uint64_t pm_read_ticks(void)
{
    if (!g_pm_ready || g_pm_port == 0U) {
        return 0ULL;
    }

    uint64_t raw = (uint64_t)io_in32(g_pm_port) & g_pm_mask;
    uint64_t delta = (raw - g_pm_last_raw) & g_pm_mask;
    g_pm_accum_ticks += delta;
    g_pm_last_raw = raw;
    return g_pm_accum_ticks;
}

static uint64_t pm_read_ns(void)
{
    if (!g_pm_ready) {
        return 0ULL;
    }

    uint64_t ticks = pm_read_ticks();
    __uint128_t num = (__uint128_t)ticks * (__uint128_t)NS_PER_SEC;
    return (uint64_t)(num / ACPI_PM_FREQ_HZ);
}

static const struct timer_source g_acpi_pm_source = {
    .name       = "acpi_pm",
    .rating     = TIMER_RATING_ACPI_PM,
    .read_ns    = pm_read_ns,
    .read_ticks = pm_read_ticks
};

static void pm_timer_init_common(void)
{
    if (g_pm_ready) {
        return;
    }

    uint32_t port = acpi_pm_get_port();
    if (port == 0U) {
        return;
    }

    g_pm_port = (uint16_t)port;
    g_pm_mask = acpi_pm_is_32bit() ? PM_MASK_32BIT : PM_MASK_24BIT;
    g_pm_last_raw = (uint64_t)io_in32(g_pm_port) & g_pm_mask;
    g_pm_accum_ticks = 0ULL;
    g_pm_ready = true;

    kprintf(INFO, "acpi_pm: port=0x%x width=%u-bit\n",
            (unsigned)g_pm_port,
            acpi_pm_is_32bit() ? 32U : 24U);

    timer_driver_register(&g_acpi_pm_source);
}

void pm_timer_init_early(void)
{
    pm_timer_init_common();
}

void pm_timer_init_late(void)
{
    pm_timer_init_common();
}