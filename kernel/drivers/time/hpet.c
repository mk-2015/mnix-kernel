#include <time.h>
#include <acpi.h>
#include <acpi/main.h>
#include <mm/vmm.h>
#include <printk.h>

#define HPET_REG_GCAP_ID     0x000ULL
#define HPET_REG_GEN_CONF    0x010ULL
#define HPET_REG_MAIN_CNT    0x0F0ULL
#define HPET_GEN_CONF_ENABLE (1ULL << 0)

#define HPET_MMIO_VIRT_BASE  0xffffc00000100000ULL
#define HPET_MMIO_MAP_SIZE   0x1000ULL
#define HPET_PAGE_MASK       0xfffULL
#define HPET_MAX_PERIOD_FS   100000000ULL

struct acpi_gas_packed {
    uint8_t  space_id;
    uint8_t  bit_width;
    uint8_t  bit_offset;
    uint8_t  access_width;
    uint64_t address;
} __attribute__((packed));

struct acpi_hpet_raw {
    ACPI_TABLE_HEADER      hdr;
    uint32_t               event_timer_block_id;
    struct acpi_gas_packed base_addr;
    uint8_t                hpet_number;
    uint16_t               min_tick;
    uint8_t                page_protection;
} __attribute__((packed));

static volatile uint8_t *g_hpet_base = NULL;
static uint64_t          g_hpet_period_fs = 0;

static inline uint64_t hpet_rd64(uint64_t off)
{
    return *(volatile uint64_t *)(g_hpet_base + off);
}

static inline void hpet_wr64(uint64_t off, uint64_t val)
{
    *(volatile uint64_t *)(g_hpet_base + off) = val;
}

static uint64_t hpet_read_ticks(void)
{
    if (!g_hpet_base) {
        return 0ULL;
    }
    return hpet_rd64(HPET_REG_MAIN_CNT);
}

static uint64_t hpet_read_ns(void)
{
    if (!g_hpet_base || g_hpet_period_fs == 0) {
        return 0ULL;
    }

    uint64_t ticks = hpet_rd64(HPET_REG_MAIN_CNT);
    __uint128_t fs = (__uint128_t)ticks * (__uint128_t)g_hpet_period_fs;
    return (uint64_t)(fs / 1000000ULL);
}

static const struct timer_source g_hpet_source = {
    .name       = "hpet",
    .rating     = TIMER_RATING_HPET,
    .read_ns    = hpet_read_ns,
    .read_ticks = hpet_read_ticks
};

void hpet_timer_init_late(void)
{
    ACPI_TABLE_HEADER *hdr = acpi_find_table(ACPI_SIG_HPET, 0);
    if (!hdr || hdr->Length < sizeof(struct acpi_hpet_raw)) {
        return;
    }

    const struct acpi_hpet_raw *tbl = (const struct acpi_hpet_raw *)hdr;
    if (tbl->base_addr.space_id != 0 || tbl->base_addr.address == 0) {
        return;
    }

    uint64_t phys = tbl->base_addr.address;
    uint64_t page_off = phys & HPET_PAGE_MASK;

    if (!vmm_map_mmio(HPET_MMIO_VIRT_BASE, phys, HPET_MMIO_MAP_SIZE)) {
        kprintf(WARNING, "hpet: failed to map MMIO 0x%llx\n", (unsigned long long)phys);
        return;
    }

    g_hpet_base = (volatile uint8_t *)(HPET_MMIO_VIRT_BASE + page_off);
    g_hpet_period_fs = hpet_rd64(HPET_REG_GCAP_ID) >> 32;
    if (g_hpet_period_fs == 0 || g_hpet_period_fs > HPET_MAX_PERIOD_FS) {
        g_hpet_base = NULL;
        g_hpet_period_fs = 0;
        return;
    }

    uint64_t cfg = hpet_rd64(HPET_REG_GEN_CONF);
    hpet_wr64(HPET_REG_GEN_CONF, cfg | HPET_GEN_CONF_ENABLE);

    timer_driver_register(&g_hpet_source);
}