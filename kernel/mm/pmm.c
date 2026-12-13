#include <mm/pmm.h>
#include <sync/spinlock.h>

static uint8_t *bitmap = NULL;
static uint64_t max_pages = 0;       /* Highest tracked page index + 1 */
static uint64_t highest_phys = 0;
static uint64_t total_usable_pages = 0;
static uint64_t free_page_count = 0;
static uint64_t alloc_hint = 1;      /* Skip page 0 */
static uint64_t hhdm = 0;
static spinlock_t pmm_lock = SPINLOCK_INIT;

static inline void bit_set(uint64_t page)
{
    bitmap[page >> 3] |= (uint8_t)(1U << (page & 7));
}

static inline void bit_clear(uint64_t page)
{
    bitmap[page >> 3] &= (uint8_t)~(1U << (page & 7));
}

static inline bool bit_test(uint64_t page)
{
    return (bitmap[page >> 3] & (uint8_t)(1U << (page & 7))) != 0;
}

static void mark_region_used(uint64_t base, uint64_t length)
{
    if (length == 0) {
        return;
    }
    uint64_t start = ALIGN_DOWN(base, PAGE_SIZE) >> PAGE_SHIFT;
    uint64_t end = ALIGN_UP(base + length, PAGE_SIZE) >> PAGE_SHIFT;
    if (end > max_pages) {
        end = max_pages;
    }

    for (uint64_t p = start; p < end; p++) {
        if (!bit_test(p)) {
            bit_set(p);
            if (free_page_count > 0) {
                free_page_count--;
            }
        }
    }
}

static void mark_region_free(uint64_t base, uint64_t length)
{
    if (length < PAGE_SIZE) {
        return;
    }
    /* Align start up and end down so partial pages are not treated as free */
    uint64_t start = ALIGN_UP(base, PAGE_SIZE) >> PAGE_SHIFT;
    uint64_t end = ALIGN_DOWN(base + length, PAGE_SIZE) >> PAGE_SHIFT;
    if (start == 0) {
        start = 1; /* Keep page 0 reserved */
    }
    if (end > max_pages) {
        end = max_pages;
    }

    for (uint64_t p = start; p < end; p++) {
        if (bit_test(p)) {
            bit_clear(p);
            free_page_count++;
        }
    }
}

void pmm_init(const struct limine_memmap_response *memmap,
              uint64_t hhdm_offset)
{
    hhdm = hhdm_offset;
    highest_phys = 0;
    total_usable_pages = 0;
    free_page_count = 0;

    if (!memmap || memmap->entry_count == 0) {
        return;
    }

    /* Pass 1: find highest physical address and count usable pages */
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        const struct limine_memmap_entry *e = memmap->entries[i];
        uint64_t top = e->base + e->length;
        if (top > highest_phys) {
            highest_phys = top;
        }
        if (e->type == LIMINE_MEMMAP_USABLE) {
            uint64_t s = ALIGN_UP(e->base, PAGE_SIZE);
            uint64_t end = ALIGN_DOWN(e->base + e->length, PAGE_SIZE);
            if (end > s) {
                total_usable_pages += (end - s) >> PAGE_SHIFT;
            }
        }
    }

    max_pages = ALIGN_UP(highest_phys, PAGE_SIZE) >> PAGE_SHIFT;
    uint64_t bitmap_bytes = ALIGN_UP((max_pages + 7) / 8, PAGE_SIZE);
    uint64_t bitmap_pages = bitmap_bytes >> PAGE_SHIFT;

    /* Pass 2: find a usable region big enough to hold the bitmap */
    uint64_t bitmap_phys = 0;
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        const struct limine_memmap_entry *e = memmap->entries[i];
        if (e->type != LIMINE_MEMMAP_USABLE) {
            continue;
        }
        uint64_t s = ALIGN_UP(e->base, PAGE_SIZE);
        uint64_t end = ALIGN_DOWN(e->base + e->length, PAGE_SIZE);
        if (end > s && ((end - s) >> PAGE_SHIFT) >= bitmap_pages) {
            bitmap_phys = s;
            break;
        }
    }

    if (bitmap_phys == 0) {
        return; /* No usable block large enough for bitmap */
    }

    bitmap = (uint8_t *)(bitmap_phys + hhdm);

    /* Mark all pages used initially */
    for (uint64_t b = 0; b < bitmap_bytes; b++) {
        bitmap[b] = 0xFF;
    }
    free_page_count = 0;

    /* Pass 3: mark usable regions free */
    for (uint64_t i = 0; i < memmap->entry_count; i++) {
        const struct limine_memmap_entry *e = memmap->entries[i];
        if (e->type == LIMINE_MEMMAP_USABLE) {
            mark_region_free(e->base, e->length);
        }
    }

    /* Reserve page 0 and the bitmap's own pages */
    mark_region_used(0, PAGE_SIZE);
    mark_region_used(bitmap_phys, bitmap_bytes);
    alloc_hint = 1;
}

uint64_t pmm_alloc_pages(size_t count)
{
    uint64_t flags = spin_lock_irqsave(&pmm_lock);

    if (!bitmap || count == 0 || free_page_count < count || max_pages <= 1) {
        spin_unlock_irqrestore(&pmm_lock, flags);
        return 0;
    }

    uint64_t run_start = 0;
    size_t run_len = 0;

    /* Search from hint to end, then wrap from page 1 to hint */
    for (int pass = 0; pass < 2; pass++) {
        uint64_t start = (pass == 0) ? alloc_hint : 1;
        uint64_t end = (pass == 0) ? max_pages : alloc_hint;
        run_len = 0;

        for (uint64_t p = start; p < end; p++) {
            if (!bit_test(p)) {
                if (run_len == 0) {
                    run_start = p;
                }
                run_len++;
                if (run_len == count) {
                    for (uint64_t k = 0; k < count; k++) {
                        bit_set(run_start + k);
                    }
                    free_page_count -= count;
                    alloc_hint = run_start + count;
                    if (alloc_hint >= max_pages) {
                        alloc_hint = 1;
                    }
                    spin_unlock_irqrestore(&pmm_lock, flags);
                    return run_start << PAGE_SHIFT;
                }
            } else {
                run_len = 0;
            }
        }
    }

    spin_unlock_irqrestore(&pmm_lock, flags);
    return 0;
}

uint64_t pmm_alloc_page(void)
{
    return pmm_alloc_pages(1);
}

void pmm_free_pages(uint64_t phys_addr, size_t count)
{
    if (!bitmap || count == 0 || phys_addr == 0) {
        return;
    }
    if ((phys_addr & (PAGE_SIZE - 1)) != 0) {
        return; /* Misaligned physical address */
    }

    uint64_t flags = spin_lock_irqsave(&pmm_lock);

    uint64_t start = phys_addr >> PAGE_SHIFT;
    if (start == 0 || start + count > max_pages) {
        spin_unlock_irqrestore(&pmm_lock, flags);
        return;
    }

    for (size_t i = 0; i < count; i++) {
        if (bit_test(start + i)) {
            bit_clear(start + i);
            free_page_count++;
        }
    }

    if (start < alloc_hint) {
        alloc_hint = start;
    }

    spin_unlock_irqrestore(&pmm_lock, flags);
}

void pmm_free_page(uint64_t phys_addr)
{
    pmm_free_pages(phys_addr, 1);
}


void pmm_get_stats(struct pmm_stats *out)
{
    if (!out) {
        return;
    }
    uint64_t flags = spin_lock_irqsave(&pmm_lock);
    out->total_pages = max_pages;
    out->usable_pages = total_usable_pages;
    out->free_pages = free_page_count;
    out->used_pages = (max_pages > free_page_count) ? (max_pages - free_page_count) : 0;
    spin_unlock_irqrestore(&pmm_lock, flags);
}