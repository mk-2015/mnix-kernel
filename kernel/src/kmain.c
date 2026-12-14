/* #include <stdbool.h>
- #include <stdint.h>
- Defined in common.h
 */
#include <dmg/dmg.h>
#include <boot/limine.h>
#include <serial/serial.h>
#include <acpi/main.h>
#include <fb/framebuffer.h>
#include <printk.h>
#include <smp/smp.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <mm/heap.h>
#include <sched/sched.h>
#include <sched/kthread.h>
#include <fs/vfs.h>
#include <tty/tty.h>
#include <arch/gdt.h>
#include <arch/idt.h>
#include <common.h>
#include <kpanic.h>

__attribute__((used, section(".limine_requests")))
static volatile uint64_t base_revision[] = LIMINE_BASE_REVISION(3);

__attribute__((used, section(".limine_requests")))
static volatile struct limine_memmap_request memmap_req = {
    .id = LIMINE_MEMMAP_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_hhdm_request hhdm_req = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_executable_address_request kernel_addr_req = {
    .id = LIMINE_EXECUTABLE_ADDRESS_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_rsdp_request rsdp_request = {
    .id = LIMINE_RSDP_REQUEST_ID,
    .revision = 0
};

void* get_rsdp_pointer(void)
{
    return rsdp_request.response->address;
}

static void dump_subsystems(const char *stage)
{
    size_t count = dmg_subsystem_count();
    for (size_t i = 0; i < count; i++) {
        const struct dmg_subsystem *s = dmg_get_subsystem(i);
        if (!s) {
            continue;
        }
        kprintf(INFO, "[%s] subsys '%s': early=%d prio=%d loaded=%d rc=%d\n",
                stage,
                s->name ? s->name : "<null>",
                s->early_boot ? 1 : 0,
                (int)s->priority,
                s->loaded ? 1 : 0,
                s->last_rc);
    }
}

void mnix_mm_init(void)
{
    if (!memmap_req.response || !hhdm_req.response) {
        kprintf(ERROR, "Limine memmap or HHDM response missing\n");
        return;
    }

    uint64_t hhdm_offset = hhdm_req.response->offset;
    pmm_init(memmap_req.response, hhdm_offset);

    struct pmm_stats stats;
    pmm_get_stats(&stats);
    kprintf(INFO, "PMM ready: free=%llu pages, usable=%llu pages, hhdm=0x%llx\n",
            (unsigned long long)stats.free_pages,
            (unsigned long long)stats.usable_pages,
            (unsigned long long)hhdm_offset);

    if (!kernel_addr_req.response) {
        kprintf(WARNING, "Limine kernel address response missing; skipping VMM switch\n");
        return;
    }

    kprintf(INFO, "Loading Virtual Memory Manager...\n");
    vmm_init(memmap_req.response, kernel_addr_req.response, hhdm_offset);
    kprintf(INFO, "VMM ready: pml4=0x%llx\n",
            (unsigned long long)vmm_get_kernel_pml4());
}

void test_kernel_heap(void)
{
    kprintf(INFO, "Testing Heap...\n");
    uint32_t ok_pages = 0;

    for (int i = 0; i < 256 * 4; i++) {
        uint8_t *page = (uint8_t *)kmalloc(4096);
        if (!page) {
            kprintf(ERROR, "kmalloc(4096) returned NULL at iteration %d\n", i);
            break;
        }

        for (size_t j = 0; j < 4096; j++) {
            page[j] = 0xAE;
        }

        bool valid = true;
        for (size_t j = 0; j < 4096; j++) {
            if (page[j] != 0xAE) {
                kprintf(ERROR, "Faulty byte at page %d, offset %zu: got 0x%x\n",
                        i, j, page[j]);
                valid = false;
                break;
            }
        }

        if (valid) {
            ok_pages++;
        }

        kfree(page);
    }
    kprintf(INFO, "Heap test complete: %u/%d pages passed\n", ok_pages, 256 * 4);
}

void kmain(void)
{
    if (!LIMINE_BASE_REVISION_SUPPORTED(base_revision)) {
        for (;;) {
            halt();
        }
    }

    if (rsdp_request.response == NULL || rsdp_request.response->address == NULL) {
        for (;;) {
            halt();
        }
    }

    void *rsdp_address = rsdp_request.response->address;
    (void)rsdp_address;

    init_klog(KLOG_FIXED_BUFFER);

    dmg_init();
    kprintf(INFO, "Detecting subsystems...\n");
    size_t subsys = dmg_detect_subsystems();
    kprintf(INFO, "Detected %llu subsystems\n", (unsigned long long)subsys);

    kprintf(INFO, "Loading early drivers...\n");
    if (dmg_load_early_drivers() != 0) {
        kprintf(ERROR, "Couldn't load some early drivers\n");
    } else {
        kprintf(INFO, "Early drivers ready\n");
    }
    dump_subsystems("early");

    if (tty_switch_by_name("tty0") != 0)
        tty_switch_by_name("ttyS0");
    klog_attach_tty(TTY_CURRENT);
    tty_clear();

    kprintf(INFO, "MNIX booting...\n");
    kprintf(DEBUG, "MNIX Compiled in %s at %s\n", __DATE__, __TIME__);
    kprintf(INFO, "Loading GDT & IDT...\n");
    gdt_init();
    idt_init();
    kprintf(INFO, "Loading Physical Memory Manager...\n");
    mnix_mm_init();
    kprintf(INFO, "Initializing Kernel Heap...\n");
    if (kh_init() != 0) {
        BUG("Heap init failed");
    }
    kprintf(INFO, "Kernel Heap ready at 0x%llx\n", HEAP_BASE);
    kprintf(INFO, "Heap size: %lld\n", kh_size());
    kprintf(INFO, "ACPI RSDP address: 0x%llx\n",
            (unsigned long long)(uintptr_t)rsdp_address);
    test_kernel_heap();
    init_klog(KLOG_HEAP_BUFFER);
    const struct fb_info *info = fb_get_info();
    if (info) {
        kprintf(INFO, "Framebuffer from limine, bpp=%d, res=%llux%llu, hscanline=%llu, blue=%d, green=%d, red=%d\n",
                info->bpp,
                (unsigned long long)info->width,
                (unsigned long long)info->height,
                (unsigned long long)info->pitch,
                info->blue_shift,
                info->green_shift,
                info->red_shift);
    }

    kprintf(INFO, "Loading scheduler...\n");
    sched_init();
    kprintf(INFO, "Starting kthread subsystem\n");
    kthread_subsys_init();

    kprintf(INFO, "Gathering ACPI Tables...\n");
    if (acpi_gather_tables() != 0) {
        kprintf(CRITICAL, "Failure to get ACPI Tables");
        kprintf(CRITICAL, "System cannot boot without ACPI\n");
        panic(NULL, "System cannot continue without ACPI\n");   
    }

    kprintf(INFO, "Bringing up SMP...\n");
    smp_init();
    kprintf(INFO, "CPUs online %d\n", smp_online_count());

    // someday
    //kprintf(INFO, "Loading VFS Subsystem...\n");
    //vfs_init();

    kprintf(INFO, "Loading remaining subsystem drivers...\n");
    int failure = dmg_load_subsystem_drivers();
    if (failure != 0) {
        kprintf(ERROR, "Couldn't load some drivers\n");
    } else {
        kprintf(INFO, "Successfully loaded drivers\n");
    }
    dump_subsystems("late");

    kprintf(INFO, "Entering scheduler loop\n");
    sched_loop();

    kprintf(INFO, "MNIX has nothing to do, halting...\n");

    for (;;) {
        halt();
    }
}