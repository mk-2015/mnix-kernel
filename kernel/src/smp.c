#include <smp/smp.h>
#include <arch/gdt.h>
#include <arch/idt.h>
#include <mm/vmm.h>
#include <sched/sched.h>
#include <printk.h>

#define MSR_IA32_APIC_BASE     0x1BU
#define IA32_APIC_BASE_ADDR_MASK 0x000FFFFFFFFFF000ULL
#define LAPIC_ID_REG_OFFSET    0x020U

extern uint64_t hhdm;

__attribute__((used, section(".limine_requests")))
static volatile struct limine_mp_request g_mp_req = {
    .id = LIMINE_MP_REQUEST_ID,
    .revision = 0,
    .flags = 0
};

static struct cpu_local g_cpus[SMP_MAX_CPUS];
static uint32_t g_cpu_count = 0;
static volatile uint32_t g_online_cpus = 0;

static inline void smp_write_cr3(uint64_t cr3)
{
    __asm__ volatile("mov %0, %%cr3" : : "r"(cr3) : "memory");
}

static inline void smp_hlt_forever(void)
{
    for (;;) {
        __asm__ volatile("hlt");
    }
}

static inline uint64_t smp_rdmsr(uint32_t msr)
{
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | (uint64_t)lo;
}

static uint32_t smp_read_lapic_id(void)
{
    uint64_t apic_phys = smp_rdmsr(MSR_IA32_APIC_BASE) & IA32_APIC_BASE_ADDR_MASK;
    if (apic_phys == 0ULL || hhdm == 0ULL) {
        return 0U;
    }

    if (!vmm_ensure_hhdm_mapped(apic_phys, 0x1000ULL)) {
        return 0U;
    }

    volatile uint32_t *lapic_id_reg =
        (volatile uint32_t *)(uintptr_t)(apic_phys + hhdm + LAPIC_ID_REG_OFFSET);
    return (*lapic_id_reg >> 24) & 0xFFU;
}

uint32_t smp_this_cpu_index(void)
{
    if (g_cpu_count <= 1U) {
        return 0U;
    }

    uint32_t lapic_id = smp_read_lapic_id();
    for (uint32_t i = 0; i < g_cpu_count; i++) {
        if (g_cpus[i].lapic_id == lapic_id) {
            return i;
        }
    }
    return 0U;
}

static void smp_ap_entry(struct limine_mp_info *info)
{
    uint32_t idx = (info && info->extra_argument < SMP_MAX_CPUS)
                     ? (uint32_t)info->extra_argument
                     : 0U;

    gdt_init();
    idt_init();

    uint64_t kpml4 = vmm_get_kernel_pml4();
    if (kpml4 != 0ULL) {
        smp_write_cr3(kpml4);
    }

    sched_ap_init(idx);

    if (idx < SMP_MAX_CPUS) {
        g_cpus[idx].online = true;
    }

    __atomic_fetch_add(&g_online_cpus, 1U, __ATOMIC_SEQ_CST);
    smp_hlt_forever();
}

void smp_init(void)
{
    g_cpu_count = 0U;
    g_online_cpus = 0U;

    if (!g_mp_req.response || g_mp_req.response->cpu_count == 0) {
        kprintf(WARNING, "smp: Limine MP response unavailable; single-core mode\n");
        g_cpus[0].cpu_index = 0U;
        g_cpus[0].lapic_id = 0U;
        g_cpus[0].is_bsp = true;
        g_cpus[0].online = true;
        g_cpu_count = 1U;
        g_online_cpus = 1U;
        return;
    }

    struct limine_mp_response *resp = g_mp_req.response;
    uint64_t total = resp->cpu_count;
    if (total > SMP_MAX_CPUS) {
        kprintf(WARNING, "smp: clamping %llu CPUs to SMP_MAX_CPUS=%u\n",
                (unsigned long long)total, SMP_MAX_CPUS);
        total = SMP_MAX_CPUS;
    }

    uint32_t bsp_id = resp->bsp_lapic_id;
    uint32_t ap_expected = 0U;

    for (uint64_t i = 0; i < total; i++) {
        struct limine_mp_info *info = resp->cpus[i];
        if (!info) {
            continue;
        }

        uint32_t idx = g_cpu_count++;
        bool is_bsp = (info->lapic_id == bsp_id);

        g_cpus[idx].cpu_index = idx;
        g_cpus[idx].lapic_id = info->lapic_id;
        g_cpus[idx].is_bsp = is_bsp;
        g_cpus[idx].online = is_bsp;

        if (is_bsp) {
            __atomic_fetch_add(&g_online_cpus, 1U, __ATOMIC_SEQ_CST);
            continue;
        }

        ap_expected++;
        info->extra_argument = idx;
        __atomic_store_n(&info->goto_address, smp_ap_entry, __ATOMIC_RELEASE);
    }

    /* Wait briefly for APs to come online (bounded spin so boot never hangs) */
    uint64_t spins = 0;
    const uint64_t max_spins = 50000000ULL;
    while (__atomic_load_n(&g_online_cpus, __ATOMIC_ACQUIRE) < g_cpu_count &&
           spins < max_spins) {
        spins++;
        __asm__ volatile("pause");
    }

    kprintf(INFO, "smp: %u/%u CPUs online (bsp_lapic_id=%u)\n",
            __atomic_load_n(&g_online_cpus, __ATOMIC_SEQ_CST),
            g_cpu_count,
            bsp_id);
    (void)ap_expected;
}

uint32_t smp_cpu_count(void)
{
    return g_cpu_count;
}

uint32_t smp_online_count(void)
{
    return __atomic_load_n(&g_online_cpus, __ATOMIC_SEQ_CST);
}

const struct cpu_local *smp_get_cpu(uint32_t index)
{
    if (index >= g_cpu_count) {
        return NULL;
    }
    return &g_cpus[index];
}