#pragma once

#include <common.h>
#include <mm/pmm.h>
#include <boot/limine.h>

#define PTE_PRESENT  (1ULL << 0)
#define PTE_WRITABLE (1ULL << 1)
#define PTE_USER     (1ULL << 2)
#define PTE_PWT      (1ULL << 3)
#define PTE_PCD      (1ULL << 4)
#define PTE_ACCESSED (1ULL << 5)
#define PTE_DIRTY    (1ULL << 6)
#define PTE_PS       (1ULL << 7)
#define PTE_GLOBAL   (1ULL << 8)
#define PTE_NX       (1ULL << 63)

#define PTE_ADDR_MASK 0x000FFFFFFFFFF000ULL

void vmm_init(const struct limine_memmap_response *memmap,
              const struct limine_executable_address_response *exec_addr,
              uint64_t hhdm_offset);

bool vmm_ensure_hhdm_mapped(uint64_t phys, size_t size);

uint64_t vmm_get_kernel_pml4(void);
void vmm_switch_pml4(uint64_t pml4_phys);

bool vmm_map_page(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint64_t flags);
bool vmm_map_mmio(uint64_t virt, uint64_t phys, size_t size);
bool vmm_unmap_page(uint64_t pml4_phys, uint64_t virt, bool free_phys);
uint64_t vmm_virt_to_phys(uint64_t pml4_phys, uint64_t virt);