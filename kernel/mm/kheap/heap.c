#include <mm/heap.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <kpanic.h>
#include <printk.h>
#include <util.h>
#include <sync/spinlock.h>

#define MAGIC 0x4B48454150424C4BULL
#define ALIGN 16

struct kheap_block {
    uint64_t magic;
    size_t size;
    bool is_free;
    struct kheap_block *next;
    struct kheap_block *prev;
} __attribute__((aligned(16))); /* 48 bytes: keeps payload 16-byte aligned */

static uint64_t heap_current_size = 0;
static struct kheap_block *heap_head = NULL;
static spinlock_t kheap_lock = SPINLOCK_INIT;

static size_t align_up(size_t size)
{
    return (size + ALIGN - 1) & ~(ALIGN - 1);
}

/* Internal resize: caller MUST already hold kheap_lock */
static int kh_resize_locked(size_t new_size)
{
    new_size = ALIGN_UP(new_size, 4096);
    if (new_size <= heap_current_size) {
        return 0;
    }

    size_t old_size = heap_current_size;
    size_t diff = new_size - old_size;
    size_t pages = diff / 4096;

    for (size_t i = 0; i < pages; i++) {
        uint64_t phys = pmm_alloc_page();
        if (!phys) {
            return -1;
        }
        if (!vmm_map_page(vmm_get_kernel_pml4(),
                          HEAP_BASE + old_size + (i * 4096),
                          phys,
                          PTE_PRESENT | PTE_WRITABLE)) {
            pmm_free_page(phys);
            return -1;
        }
    }

    heap_current_size = new_size;

    /* Extend the last block (or append a new free block) to cover new pages */
    if (heap_head) {
        struct kheap_block *tail = heap_head;
        while (tail->next) {
            tail = tail->next;
        }
        if (tail->is_free) {
            tail->size += diff;
        } else {
            struct kheap_block *new_tail = (struct kheap_block *)(HEAP_BASE + old_size);
            new_tail->magic = MAGIC;
            new_tail->size = diff - sizeof(struct kheap_block);
            new_tail->is_free = true;
            new_tail->next = NULL;
            new_tail->prev = tail;
            tail->next = new_tail;
        }
    }

    return 0;
}

int kh_init(void)
{
    uint64_t flags = spin_lock_irqsave(&kheap_lock);

    size_t initial_size = 4096 * 256 * 4; /* 4 MiB */
    if (kh_resize_locked(initial_size) != 0) {
        spin_unlock_irqrestore(&kheap_lock, flags);
        return -1;
    }

    heap_head = (struct kheap_block *)HEAP_BASE;
    heap_head->magic = MAGIC;
    heap_head->size = initial_size - sizeof(struct kheap_block);
    heap_head->is_free = true;
    heap_head->next = NULL;
    heap_head->prev = NULL;

    spin_unlock_irqrestore(&kheap_lock, flags);
    return 0;
}

size_t kh_size(void)
{
    return __atomic_load_n(&heap_current_size, __ATOMIC_RELAXED);
}

int kh_resize(size_t new_size)
{
    uint64_t flags = spin_lock_irqsave(&kheap_lock);
    int ret = kh_resize_locked(new_size);
    spin_unlock_irqrestore(&kheap_lock, flags);
    return ret;
}

void *kmalloc(size_t size)
{
    if (size == 0) {
        return NULL;
    }

    uint64_t flags = spin_lock_irqsave(&kheap_lock);
    size = align_up(size);

    for (int attempt = 0; attempt < 2; attempt++) {
        struct kheap_block *curr = heap_head;
        while (curr) {
            if (curr->is_free && curr->size >= size) {
                if (curr->size >= size + sizeof(struct kheap_block) + ALIGN) {
                    struct kheap_block *next =
                        (struct kheap_block *)((char *)curr + sizeof(struct kheap_block) + size);
                    next->magic = MAGIC;
                    next->size = curr->size - size - sizeof(struct kheap_block);
                    next->is_free = true;
                    next->next = curr->next;
                    next->prev = curr;
                    if (curr->next) {
                        curr->next->prev = next;
                    }
                    curr->next = next;
                    curr->size = size;
                }
                curr->is_free = false;
                spin_unlock_irqrestore(&kheap_lock, flags);
                return (void *)(curr + 1);
            }
            curr = curr->next;
        }

        if (attempt == 0) {
            if (kh_resize_locked(heap_current_size + size + sizeof(struct kheap_block) * 2) != 0) {
                break;
            }
        }
    }

    spin_unlock_irqrestore(&kheap_lock, flags);
    return NULL;
}

void kfree(void *ptr)
{
    if (!ptr) {
        return;
    }

    uint64_t flags = spin_lock_irqsave(&kheap_lock);
    struct kheap_block *block = (struct kheap_block *)ptr - 1;
    if (block->magic != MAGIC) {
        spin_unlock_irqrestore(&kheap_lock, flags);
        panic(NULL, "Invalid heap free: corruption detected");
    }
    block->is_free = true;

    if (block->next && block->next->is_free) {
        block->size += sizeof(struct kheap_block) + block->next->size;
        block->next = block->next->next;
        if (block->next) {
            block->next->prev = block;
        }
    }
    if (block->prev && block->prev->is_free) {
        block->prev->size += sizeof(struct kheap_block) + block->size;
        block->prev->next = block->next;
        if (block->next) {
            block->next->prev = block->prev;
        }
    }
    spin_unlock_irqrestore(&kheap_lock, flags);
}

void *kcalloc(size_t nmemb, size_t size)
{
    if (nmemb == 0 || size == 0) {
        return NULL;
    }
    size_t total = nmemb * size;
    if (total / nmemb != size) {
        return NULL;
    }
    void *ptr = kmalloc(total);
    if (ptr) {
        k_memset(ptr, 0, total);
    }
    return ptr;
}

void *krealloc(void *ptr, size_t new_size)
{
    if (!ptr) {
        return kmalloc(new_size);
    }
    if (new_size == 0) {
        kfree(ptr);
        return NULL;
    }

    struct kheap_block *block = (struct kheap_block *)ptr - 1;
    if (block->magic != MAGIC) {
        panic(NULL, "Invalid krealloc: corruption detected");
    }
    if (block->size >= align_up(new_size)) {
        return ptr;
    }

    void *new_ptr = kmalloc(new_size);
    if (new_ptr) {
        k_memcpy(new_ptr, ptr, block->size);
        kfree(ptr);
    }
    return new_ptr;
}
