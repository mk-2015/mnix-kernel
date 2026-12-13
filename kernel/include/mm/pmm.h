#pragma once

#include <common.h>
#include <boot/limine.h>

#define PAGE_SIZE       0x1000ULL
#define PAGE_SHIFT      12

#define ALIGN_UP(x, a)   (((x) + ((a) - 1)) & ~((a) - 1))
#define ALIGN_DOWN(x, a) ((x) & ~((a) - 1))

struct pmm_stats {
    uint64_t total_pages;
    uint64_t usable_pages;
    uint64_t free_pages;
    uint64_t used_pages;
};

void pmm_init(const struct limine_memmap_response *memmap,
              uint64_t hhdm_offset);

/* Returns physical address of a single 4 KiB page, or 0 on failure */
uint64_t pmm_alloc_page(void);

/* Returns physical address of `count` contiguous 4 KiB pages, or 0 on failure */
uint64_t pmm_alloc_pages(size_t count);

void pmm_free_page(uint64_t phys_addr);
void pmm_free_pages(uint64_t phys_addr, size_t count);

void pmm_get_stats(struct pmm_stats *out);