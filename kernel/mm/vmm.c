#include <mm/vmm.h>
#include <sync/spinlock.h>

#define MSR_IA32_EFER 0xC0000080U
#define EFER_NXE      (1ULL << 11)

#ifndef PTE_PWT
#define PTE_PWT (1ULL << 3)
#endif

#ifndef PTE_PCD
#define PTE_PCD (1ULL << 4)
#endif

static uint64_t kernel_pml4_phys = 0;
uint64_t hhdm = 0;
static spinlock_t vmm_lock = SPINLOCK_INIT;

static inline void enable_nxe(void)
{
    uint64_t efer = rdmsr(MSR_IA32_EFER);
    if (!(efer & EFER_NXE)) {
        wrmsr(MSR_IA32_EFER, efer | EFER_NXE);
    }
}

static inline uint64_t *pt_ptr(uint64_t phys)
{
    return (uint64_t *)(phys + hhdm);
}

static inline void zero_page_phys(uint64_t phys)
{
    uint64_t *p = pt_ptr(phys);
    for (size_t i = 0; i < 512; i++) {
        p[i] = 0;
    }
}

static inline void invlpg(uint64_t virt)
{
    __asm__ __volatile__("invlpg (%0)" : : "r"(virt) : "memory");
}

static uint64_t *get_or_create_next_table(uint64_t *table, size_t idx,
                                         uint64_t alloc_flags, bool create)
{
    uint64_t entry = table[idx];
    if (entry & PTE_PRESENT) {
        if (entry & PTE_PS) {
            return NULL; /* Already a huge page leaf */
        }
        return pt_ptr(entry & PTE_ADDR_MASK);
    }

    if (!create) {
        return NULL;
    }

    uint64_t next_phys = pmm_alloc_page();
    if (next_phys == 0) {
        return NULL;
    }
    zero_page_phys(next_phys);
    table[idx] = (next_phys & PTE_ADDR_MASK) | alloc_flags | PTE_PRESENT;
    return pt_ptr(next_phys);
}

/* Internal unlocked map helper: caller MUST hold vmm_lock */
static bool vmm_map_page_locked(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint64_t flags)
{
    if (pml4_phys == 0) {
        return false;
    }

    size_t pml4_i = (virt >> 39) & 0x1FF;
    size_t pdpt_i = (virt >> 30) & 0x1FF;
    size_t pd_i   = (virt >> 21) & 0x1FF;
    size_t pt_i   = (virt >> 12) & 0x1FF;

    uint64_t dir_flags = PTE_WRITABLE | ((flags & PTE_USER) ? PTE_USER : 0);

    uint64_t *pml4 = pt_ptr(pml4_phys);
    uint64_t *pdpt = get_or_create_next_table(pml4, pml4_i, dir_flags, true);
    if (!pdpt) {
        return false;
    }

    uint64_t *pd = get_or_create_next_table(pdpt, pdpt_i, dir_flags, true);
    if (!pd) {
        return false;
    }

    uint64_t *pt = get_or_create_next_table(pd, pd_i, dir_flags, true);
    if (!pt) {
        return false;
    }

    pt[pt_i] = (phys & PTE_ADDR_MASK) | (flags & ~PTE_ADDR_MASK) | PTE_PRESENT;
    invlpg(virt);
    return true;
}

bool vmm_map_page(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint64_t flags)
{
    uint64_t irq_flags = spin_lock_irqsave(&vmm_lock);
    bool ok = vmm_map_page_locked(pml4_phys, virt, phys, flags);
    spin_unlock_irqrestore(&vmm_lock, irq_flags);
    return ok;
}

static bool vmm_map_2mb_locked(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint64_t flags)
{
    size_t pml4_i = (virt >> 39) & 0x1FF;
    size_t pdpt_i = (virt >> 30) & 0x1FF;
    size_t pd_i   = (virt >> 21) & 0x1FF;

    uint64_t dir_flags = PTE_WRITABLE | ((flags & PTE_USER) ? PTE_USER : 0);

    uint64_t *pml4 = pt_ptr(pml4_phys);
    uint64_t *pdpt = get_or_create_next_table(pml4, pml4_i, dir_flags, true);
    if (!pdpt) {
        return false;
    }

    uint64_t *pd = get_or_create_next_table(pdpt, pdpt_i, dir_flags, true);
    if (!pd) {
        return false;
    }

    pd[pd_i] = (phys & 0x000FFFFFE00000ULL) | (flags & ~PTE_ADDR_MASK) | PTE_PRESENT | PTE_PS;
    invlpg(virt);
    return true;
}

bool vmm_unmap_page(uint64_t pml4_phys, uint64_t virt, bool free_phys)
{
    uint64_t irq_flags = spin_lock_irqsave(&vmm_lock);

    size_t pml4_i = (virt >> 39) & 0x1FF;
    size_t pdpt_i = (virt >> 30) & 0x1FF;
    size_t pd_i   = (virt >> 21) & 0x1FF;
    size_t pt_i   = (virt >> 12) & 0x1FF;

    uint64_t *pml4 = pt_ptr(pml4_phys);
    uint64_t *pdpt = get_or_create_next_table(pml4, pml4_i, 0, false);
    if (!pdpt) {
        spin_unlock_irqrestore(&vmm_lock, irq_flags);
        return false;
    }

    uint64_t *pd = get_or_create_next_table(pdpt, pdpt_i, 0, false);
    if (!pd) {
        spin_unlock_irqrestore(&vmm_lock, irq_flags);
        return false;
    }

    uint64_t *pt = get_or_create_next_table(pd, pd_i, 0, false);
    if (!pt) {
        spin_unlock_irqrestore(&vmm_lock, irq_flags);
        return false;
    }

    uint64_t entry = pt[pt_i];
    if (!(entry & PTE_PRESENT)) {
        spin_unlock_irqrestore(&vmm_lock, irq_flags);
        return false;
    }

    uint64_t phys = entry & PTE_ADDR_MASK;
    pt[pt_i] = 0;
    invlpg(virt);

    spin_unlock_irqrestore(&vmm_lock, irq_flags);

    if (free_phys && phys != 0) {
        pmm_free_page(phys);
    }
    return true;
}

uint64_t vmm_virt_to_phys(uint64_t pml4_phys, uint64_t virt)
{
    uint64_t irq_flags = spin_lock_irqsave(&vmm_lock);

    size_t pml4_i = (virt >> 39) & 0x1FF;
    size_t pdpt_i = (virt >> 30) & 0x1FF;
    size_t pd_i   = (virt >> 21) & 0x1FF;
    size_t pt_i   = (virt >> 12) & 0x1FF;

    uint64_t *pml4 = pt_ptr(pml4_phys);
    uint64_t p4e = pml4[pml4_i];
    if (!(p4e & PTE_PRESENT)) {
        spin_unlock_irqrestore(&vmm_lock, irq_flags);
        return 0;
    }

    uint64_t *pdpt = pt_ptr(p4e & PTE_ADDR_MASK);
    uint64_t p3e = pdpt[pdpt_i];
    if (!(p3e & PTE_PRESENT)) {
        spin_unlock_irqrestore(&vmm_lock, irq_flags);
        return 0;
    }
    if (p3e & PTE_PS) {
        spin_unlock_irqrestore(&vmm_lock, irq_flags);
        return (p3e & 0x000FFFFFC0000000ULL) | (virt & 0x3FFFFFFFULL);
    }

    uint64_t *pd = pt_ptr(p3e & PTE_ADDR_MASK);
    uint64_t p2e = pd[pd_i];
    if (!(p2e & PTE_PRESENT)) {
        spin_unlock_irqrestore(&vmm_lock, irq_flags);
        return 0;
    }
    if (p2e & PTE_PS) {
        spin_unlock_irqrestore(&vmm_lock, irq_flags);
        return (p2e & 0x000FFFFFE00000ULL) | (virt & 0x1FFFFFULL);
    }

    uint64_t *pt = pt_ptr(p2e & PTE_ADDR_MASK);
    uint64_t p1e = pt[pt_i];
    if (!(p1e & PTE_PRESENT)) {
        spin_unlock_irqrestore(&vmm_lock, irq_flags);
        return 0;
    }

    spin_unlock_irqrestore(&vmm_lock, irq_flags);
    return (p1e & PTE_ADDR_MASK) | (virt & 0xFFFULL);
}

void vmm_switch_pml4(uint64_t pml4_phys)
{
    __asm__ __volatile__("mov %0, %%cr3" : : "r"(pml4_phys) : "memory");
}

uint64_t vmm_get_kernel_pml4(void)
{
    return kernel_pml4_phys;
}

bool vmm_ensure_hhdm_mapped(uint64_t phys, size_t size)
{
    uint64_t irq_flags = spin_lock_irqsave(&vmm_lock);
    uint64_t start = ALIGN_DOWN(phys, PAGE_SIZE);
    uint64_t end = ALIGN_UP(phys + size, PAGE_SIZE);

    for (uint64_t addr = start; addr < end; addr += PAGE_SIZE) {
        if (!vmm_map_page_locked(kernel_pml4_phys, addr + hhdm, addr,
                                 PTE_PRESENT | PTE_WRITABLE | PTE_NX)) {
            spin_unlock_irqrestore(&vmm_lock, irq_flags);
            return false;
        }
    }
    spin_unlock_irqrestore(&vmm_lock, irq_flags);
    return true;
}

bool vmm_map_mmio(uint64_t virt, uint64_t phys, size_t size)
{
    uint64_t irq_flags = spin_lock_irqsave(&vmm_lock);
    uint64_t start_phys = ALIGN_DOWN(phys, PAGE_SIZE);
    uint64_t end_phys = ALIGN_UP(phys + size, PAGE_SIZE);
    uint64_t offset = virt - phys;

    for (uint64_t p = start_phys; p < end_phys; p += PAGE_SIZE) {
        if (!vmm_map_page_locked(kernel_pml4_phys, p + offset, p,
                                 PTE_PRESENT | PTE_WRITABLE | PTE_NX | PTE_PCD | PTE_PWT)) {
            spin_unlock_irqrestore(&vmm_lock, irq_flags);
            return false;
        }
    }
    spin_unlock_irqrestore(&vmm_lock, irq_flags);
    return true;
}

void vmm_init(const struct limine_memmap_response *memmap,
              const struct limine_executable_address_response *exec_addr,
              uint64_t hhdm_offset)
{
    if (!memmap) {
        return;
    }

    enable_nxe();

    hhdm = hhdm_offset;
    kernel_pml4_phys = pmm_alloc_page();
    if (kernel_pml4_phys == 0) {
        return;
    }
    zero_page_phys(kernel_pml4_phys);

    uint64_t data_flags = PTE_PRESENT | PTE_WRITABLE | PTE_NX;

    /* Map memory regions into the Higher Half Direct Map */
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        const struct limine_memmap_entry *e = memmap->entries[i];
        if (e->type != LIMINE_MEMMAP_USABLE &&
            e->type != LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE &&
            e->type != LIMINE_MEMMAP_EXECUTABLE_AND_MODULES &&
            e->type != LIMINE_MEMMAP_ACPI_RECLAIMABLE &&
            e->type != LIMINE_MEMMAP_ACPI_NVS &&
            e->type != LIMINE_MEMMAP_FRAMEBUFFER) {
            continue;
        }

        uint64_t addr = ALIGN_DOWN(e->base, PAGE_SIZE);
        uint64_t end = ALIGN_UP(e->base + e->length, PAGE_SIZE);

        while (addr < end) {
            if (((addr & 0x1FFFFFULL) == 0) && ((end - addr) >= 0x200000ULL)) {
                vmm_map_2mb_locked(kernel_pml4_phys, addr + hhdm, addr, data_flags);
                addr += 0x200000ULL;
            } else {
                vmm_map_page_locked(kernel_pml4_phys, addr + hhdm, addr, data_flags);
                addr += PAGE_SIZE;
            }
        }
    }

    /* Map kernel image from physical base to virtual base (e.g. -mcmodel=kernel) */
    if (exec_addr) {
        uint64_t phys_base = ALIGN_DOWN(exec_addr->physical_base, PAGE_SIZE);
        uint64_t virt_base = ALIGN_DOWN(exec_addr->virtual_base, PAGE_SIZE);
        uint64_t span = 16ULL * 1024ULL * 1024ULL;

        for (uint64_t off = 0; off < span; off += PAGE_SIZE) {
            /* Keep executable pages mapped without PTE_NX */
            vmm_map_page_locked(kernel_pml4_phys, virt_base + off, phys_base + off,
                                PTE_PRESENT | PTE_WRITABLE);
        }
    }

    vmm_switch_pml4(kernel_pml4_phys);
}
