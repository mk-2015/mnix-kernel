#include <acpi.h>
#include <stdarg.h>

#include <printk.h>
#include <util.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <mm/heap.h>
#include <common.h>
#include <sync/spinlock.h>
#include <sync/semaphore.h>
#include <sched/sched.h>
#include <sched/kthread.h>
#include <time.h>

extern uint64_t hhdm;

static uint64_t mnix_phys_to_hhdm_virt(uint64_t phys)
{
    return phys + hhdm;
}

ACPI_STATUS AcpiOsInitialize(void)
{
    return AE_OK;
}

ACPI_STATUS AcpiOsTerminate(void)
{
    return AE_OK;
}

ACPI_PHYSICAL_ADDRESS AcpiOsGetRootPointer(void)
{
    return (ACPI_PHYSICAL_ADDRESS)get_rsdp_pointer();
}

ACPI_STATUS AcpiOsPredefinedOverride(const ACPI_PREDEFINED_NAMES *PredefinedObject,
                                   ACPI_STRING *NewValue)
{
    (void)PredefinedObject;
    if (NewValue) {
        *NewValue = NULL;
    }
    return AE_OK;
}

ACPI_STATUS AcpiOsTableOverride(ACPI_TABLE_HEADER *ExistingTable,
                              ACPI_TABLE_HEADER **NewTable)
{
    (void)ExistingTable;
    if (NewTable) {
        *NewTable = NULL;
    }
    return AE_OK;
}

ACPI_STATUS AcpiOsPhysicalTableOverride(ACPI_TABLE_HEADER *ExistingTable,
                                      ACPI_PHYSICAL_ADDRESS *NewAddress,
                                      UINT32 *NewTableLength)
{
    (void)ExistingTable;
    if (NewAddress) {
        *NewAddress = 0;
    }
    if (NewTableLength) {
        *NewTableLength = 0;
    }
    return AE_OK;
}

void *AcpiOsAllocate(ACPI_SIZE Size)
{
    if (Size == 0) {
        return NULL;
    }
    return kmalloc((size_t)Size);
}

void AcpiOsFree(void *Memory)
{
    if (!Memory) {
        return;
    }
    kfree(Memory);
}

void *AcpiOsMapMemory(ACPI_PHYSICAL_ADDRESS PhysicalAddress, ACPI_SIZE Length)
{
    if (Length == 0) {
        return NULL;
    }

    uint64_t phys_aligned = ALIGN_DOWN((uint64_t)PhysicalAddress, PAGE_SIZE);
    uint64_t offset = (uint64_t)PhysicalAddress - phys_aligned;
    size_t map_len = (size_t)ALIGN_UP(offset + (uint64_t)Length, PAGE_SIZE);

    if (!vmm_ensure_hhdm_mapped(phys_aligned, map_len)) {
        return NULL;
    }

    return (void *)(uintptr_t)(mnix_phys_to_hhdm_virt(phys_aligned) + offset);
}

void AcpiOsUnmapMemory(void *LogicalAddress, ACPI_SIZE Length)
{
    (void)LogicalAddress;
    (void)Length;
}

ACPI_STATUS AcpiOsGetPhysicalAddress(void *LogicalAddress,
                                     ACPI_PHYSICAL_ADDRESS *PhysicalAddress)
{
    if (!LogicalAddress || !PhysicalAddress) {
        return AE_BAD_PARAMETER;
    }

    uint64_t pml4 = vmm_get_kernel_pml4();
    uint64_t phys = vmm_virt_to_phys(pml4, (uint64_t)(uintptr_t)LogicalAddress);
    if (phys == 0 && (uint64_t)(uintptr_t)LogicalAddress != hhdm) {
        return AE_ERROR;
    }

    *PhysicalAddress = (ACPI_PHYSICAL_ADDRESS)phys;
    return AE_OK;
}

ACPI_STATUS AcpiOsCreateLock(ACPI_SPINLOCK *OutHandle)
{
    if (!OutHandle) {
        return AE_BAD_PARAMETER;
    }

    spinlock_t *lock = (spinlock_t *)kmalloc(sizeof(*lock));
    if (!lock) {
        return AE_NO_MEMORY;
    }

    lock->locked = 0;
    *OutHandle = (ACPI_SPINLOCK)lock;
    return AE_OK;
}

void AcpiOsDeleteLock(ACPI_SPINLOCK Handle)
{
    if (!Handle) {
        return;
    }
    kfree((void *)Handle);
}

ACPI_CPU_FLAGS AcpiOsAcquireLock(ACPI_SPINLOCK Handle)
{
    if (!Handle) {
        return 0;
    }
    spinlock_t *lock = (spinlock_t *)Handle;
    return (ACPI_CPU_FLAGS)spin_lock_irqsave(lock);
}

void AcpiOsReleaseLock(ACPI_SPINLOCK Handle, ACPI_CPU_FLAGS Flags)
{
    if (!Handle) {
        return;
    }
    spinlock_t *lock = (spinlock_t *)Handle;
    spin_unlock_irqrestore(lock, (uint64_t)Flags);
}

static const char *strip_acpi_prefix(const char *s)
{
    static const char *const prefixes[] = {
        "info:  ",
        "info: ",
        "info:",
        "warn:  ",
        "warn: ",
        "warning:  ",
        "warning: ",
        "error:   ",
        "error:  ",
        "error: ",
        "debug: ",
    };

    if (!s) {
        return "";
    }

    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        const char *p = prefixes[i];
        size_t len = 0;
        while (p[len] != '\0') {
            len++;
        }

        bool match = true;
        for (size_t j = 0; j < len; j++) {
            char a = s[j];
            char b = p[j];
            if (a >= 'A' && a <= 'Z') {
                a = (char)(a + ('a' - 'A'));
            }
            if (a != b) {
                match = false;
                break;
            }
        }

        if (match) {
            return s + len;
        }
    }

    return s;
}

void AcpiOsVprintf(const char *Format, va_list Args)
{
    kvprintf(INFO, Format, Args);
}

void AcpiOsPrintf(const char *Format, ...)
{
    if (!Format) {
        return;
    }

    char raw[512];
    va_list args;
    va_start(args, Format);
    k_vsnprintf(raw, sizeof(raw), Format, args);
    va_end(args);

    const char *msg = strip_acpi_prefix(raw);
    if (*msg != '\0') {
        kprintf(INFO, "%s", msg);
    }
}

/* --- Semaphores --- */

ACPI_STATUS AcpiOsCreateSemaphore(UINT32 MaxUnits, UINT32 InitialUnits, ACPI_SEMAPHORE *OutHandle)
{
    if (!OutHandle || MaxUnits == 0U || InitialUnits > MaxUnits) {
        return AE_BAD_PARAMETER;
    }

    struct semaphore *sem = (struct semaphore *)kmalloc(sizeof(*sem));
    if (!sem) {
        return AE_NO_MEMORY;
    }

    sema_init(sem, InitialUnits, MaxUnits);
    *OutHandle = (ACPI_SEMAPHORE)sem;
    return AE_OK;
}

ACPI_STATUS AcpiOsDeleteSemaphore(ACPI_SEMAPHORE Handle)
{
    if (!Handle) {
        return AE_BAD_PARAMETER;
    }

    kfree((void *)Handle);
    return AE_OK;
}

ACPI_STATUS AcpiOsWaitSemaphore(ACPI_SEMAPHORE Handle, UINT32 Units, UINT16 Timeout)
{
    struct semaphore *sem = (struct semaphore *)Handle;
    if (!sem || Units == 0U || Units > sem->max_count) {
        return AE_BAD_PARAMETER;
    }

    if (Timeout == 0U) {
        return (sema_try_down(sem, Units) == 0) ? AE_OK : AE_TIME;
    }

    if (Timeout == ACPI_WAIT_FOREVER) {
        return (sema_down(sem, Units) == 0) ? AE_OK : AE_ERROR;
    }

    uint64_t start_ns = timer_now_ns();
    uint64_t timeout_ns = (uint64_t)Timeout * 1000000ULL;

    for (;;) {
        if (sema_try_down(sem, Units) == 0) {
            return AE_OK;
        }
        uint64_t now_ns = timer_now_ns();
        if (now_ns > start_ns && (now_ns - start_ns) >= timeout_ns) {
            return AE_TIME;
        }
        if (now_ns == 0ULL && start_ns == 0ULL) {
            /* Fallback before active timer source is running */
            static uint32_t spins = 0;
            if (++spins > (uint32_t)Timeout * 2000U) {
                spins = 0;
                return AE_TIME;
            }
        }
        sched_yield();
    }
}

ACPI_STATUS AcpiOsSignalSemaphore(ACPI_SEMAPHORE Handle, UINT32 Units)
{
    struct semaphore *sem = (struct semaphore *)Handle;
    if (!sem || Units == 0U) {
        return AE_BAD_PARAMETER;
    }

    sema_up(sem, Units);
    return AE_OK;
}

/* --- Deferred Execution (kthread) --- */

struct mnix_acpi_exec_job {
    ACPI_OSD_EXEC_CALLBACK func;
    void                  *context;
};

static void *mnix_acpi_exec_trampoline(void *arg)
{
    struct mnix_acpi_exec_job *job = (struct mnix_acpi_exec_job *)arg;
    if (job) {
        ACPI_OSD_EXEC_CALLBACK fn = job->func;
        void *ctx = job->context;
        kfree(job);
        if (fn) {
            fn(ctx);
        }
    }
    kthread_exit(NULL);
}

ACPI_STATUS AcpiOsExecute(ACPI_EXECUTE_TYPE Type,
                          ACPI_OSD_EXEC_CALLBACK Function,
                          void *Context)
{
    (void)Type;
    if (!Function) {
        return AE_BAD_PARAMETER;
    }

    struct mnix_acpi_exec_job *job = (struct mnix_acpi_exec_job *)kmalloc(sizeof(*job));
    if (!job) {
        return AE_NO_MEMORY;
    }
    job->func = Function;
    job->context = Context;

    struct kthread_attr attr = {
        .name = "acpi_worker",
        .stack_size = KTHREAD_DEFAULT_STACK_SIZE,
        .detached = true,
        .pid = 0
    };

    tid_t tid = 0;
    if (kthread_create(&tid, &attr, mnix_acpi_exec_trampoline, job) != 0) {
        kfree(job);
        return AE_ERROR;
    }

    return AE_OK;
}

void AcpiOsWaitEventsComplete(void)
{
    sched_yield();
}

ACPI_THREAD_ID AcpiOsGetThreadId(void)
{
    struct kthread *cur = kthread_self();
    if (cur) {
        return (ACPI_THREAD_ID)cur->tid;
    }
    task_t *t = sched_current_task();
    if (t) {
        return (ACPI_THREAD_ID)t->tid;
    }
    return (ACPI_THREAD_ID)1;
}

/* --- Timing & Delay --- */

UINT64 AcpiOsGetTimer(void)
{
    /* ACPICA expects 100ns units */
    uint64_t ns = timer_now_ns();
    if (ns > 0ULL) {
        return ns / 100ULL;
    }
    static uint64_t fallback_100ns = 0;
    fallback_100ns += 10000ULL;
    return fallback_100ns;
}

void AcpiOsStall(UINT32 Microseconds)
{
    if (Microseconds == 0U) {
        return;
    }

    uint64_t start_ns = timer_now_ns();
    uint64_t wait_ns = (uint64_t)Microseconds * 1000ULL;
    if (start_ns > 0ULL) {
        while ((timer_now_ns() - start_ns) < wait_ns) {
            __asm__ __volatile__("pause");
        }
        return;
    }

    uint64_t loops = (uint64_t)Microseconds * 100ULL;
    while (loops-- > 0ULL) {
        __asm__ __volatile__("pause");
    }
}

void AcpiOsSleep(UINT64 Milliseconds)
{
    if (Milliseconds == 0ULL) {
        sched_yield();
        return;
    }

    uint64_t ns = (Milliseconds > UINT64_MAX / 1000000ULL)
                  ? UINT64_MAX
                  : (Milliseconds * 1000000ULL);
    if (timer_now_ns() > 0ULL) {
        sch_sleep(ns);
        return;
    }

    uint64_t remaining_us = (Milliseconds > UINT64_MAX / 1000ULL)
                            ? UINT64_MAX
                            : (Milliseconds * 1000ULL);
    while (remaining_us > 0ULL) {
        uint32_t chunk = (remaining_us > 1000ULL) ? 1000U : (uint32_t)remaining_us;
        AcpiOsStall(chunk);
        remaining_us -= chunk;
        sched_yield();
    }
}

ACPI_STATUS AcpiOsSignal(UINT32 Function, void *Info)
{
    (void)Function;
    (void)Info;
    return AE_OK;
}

/* --- Physical Memory & I/O Port / PCI Config Access --- */

ACPI_STATUS AcpiOsReadMemory(ACPI_PHYSICAL_ADDRESS Address, UINT64 *Value, UINT32 Width)
{
    if (!Value) {
        return AE_BAD_PARAMETER;
    }

    size_t bytes = (size_t)(Width / 8U);
    if (bytes == 0U) {
        return AE_BAD_PARAMETER;
    }

    volatile void *vaddr = (volatile void *)AcpiOsMapMemory(Address, bytes);
    if (!vaddr) {
        return AE_BAD_PARAMETER;
    }

    switch (Width) {
    case 8:  *Value = *(volatile uint8_t *)vaddr;  break;
    case 16: *Value = *(volatile uint16_t *)vaddr; break;
    case 32: *Value = *(volatile uint32_t *)vaddr; break;
    case 64: *Value = *(volatile uint64_t *)vaddr; break;
    default:
        AcpiOsUnmapMemory((void *)vaddr, bytes);
        return AE_BAD_PARAMETER;
    }

    AcpiOsUnmapMemory((void *)vaddr, bytes);
    return AE_OK;
}

ACPI_STATUS AcpiOsWriteMemory(ACPI_PHYSICAL_ADDRESS Address, UINT64 Value, UINT32 Width)
{
    size_t bytes = (size_t)(Width / 8U);
    if (bytes == 0U) {
        return AE_BAD_PARAMETER;
    }

    volatile void *vaddr = (volatile void *)AcpiOsMapMemory(Address, bytes);
    if (!vaddr) {
        return AE_BAD_PARAMETER;
    }

    switch (Width) {
    case 8:  *(volatile uint8_t *)vaddr  = (uint8_t)Value;  break;
    case 16: *(volatile uint16_t *)vaddr = (uint16_t)Value; break;
    case 32: *(volatile uint32_t *)vaddr = (uint32_t)Value; break;
    case 64: *(volatile uint64_t *)vaddr = Value;           break;
    default:
        AcpiOsUnmapMemory((void *)vaddr, bytes);
        return AE_BAD_PARAMETER;
    }

    AcpiOsUnmapMemory((void *)vaddr, bytes);
    return AE_OK;
}

static inline uint8_t mnix_inb(uint16_t port)
{
    uint8_t val;
    __asm__ __volatile__("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline uint16_t mnix_inw(uint16_t port)
{
    uint16_t val;
    __asm__ __volatile__("inw %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline uint32_t mnix_inl(uint16_t port)
{
    uint32_t val;
    __asm__ __volatile__("inl %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline void mnix_outb(uint16_t port, uint8_t val)
{
    __asm__ __volatile__("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline void mnix_outw(uint16_t port, uint16_t val)
{
    __asm__ __volatile__("outw %0, %1" : : "a"(val), "Nd"(port));
}

static inline void mnix_outl(uint16_t port, uint32_t val)
{
    __asm__ __volatile__("outl %0, %1" : : "a"(val), "Nd"(port));
}

ACPI_STATUS AcpiOsReadPort(ACPI_IO_ADDRESS Address, UINT32 *Value, UINT32 Width)
{
    if (!Value) {
        return AE_BAD_PARAMETER;
    }
    switch (Width) {
    case 8:  *Value = mnix_inb((uint16_t)Address); return AE_OK;
    case 16: *Value = mnix_inw((uint16_t)Address); return AE_OK;
    case 32: *Value = mnix_inl((uint16_t)Address); return AE_OK;
    default: return AE_BAD_PARAMETER;
    }
}

ACPI_STATUS AcpiOsWritePort(ACPI_IO_ADDRESS Address, UINT32 Value, UINT32 Width)
{
    switch (Width) {
    case 8:  mnix_outb((uint16_t)Address, (uint8_t)Value); return AE_OK;
    case 16: mnix_outw((uint16_t)Address, (uint16_t)Value); return AE_OK;
    case 32: mnix_outl((uint16_t)Address, Value); return AE_OK;
    default: return AE_BAD_PARAMETER;
    }
}

ACPI_STATUS AcpiOsReadPciConfiguration(ACPI_PCI_ID *PciId,
                                       UINT32 Reg,
                                       UINT64 *Value,
                                       UINT32 Width)
{
    if (!PciId || !Value) {
        return AE_BAD_PARAMETER;
    }

    uint32_t addr = (1U << 31) |
                    (((uint32_t)PciId->Bus & 0xFFU) << 16) |
                    (((uint32_t)PciId->Device & 0x1FU) << 11) |
                    (((uint32_t)PciId->Function & 0x07U) << 8) |
                    (Reg & ~3U);
    mnix_outl(0xCF8U, addr);
    uint32_t data = mnix_inl(0xCFCU);
    uint32_t shift = (Reg & 3U) * 8U;

    switch (Width) {
    case 8:  *Value = (data >> shift) & 0xFFU;   return AE_OK;
    case 16: *Value = (data >> shift) & 0xFFFFU; return AE_OK;
    case 32: *Value = data;                      return AE_OK;
    default: return AE_BAD_PARAMETER;
    }
}

ACPI_STATUS AcpiOsWritePciConfiguration(ACPI_PCI_ID *PciId,
                                        UINT32 Reg,
                                        UINT64 Value,
                                        UINT32 Width)
{
    if (!PciId) {
        return AE_BAD_PARAMETER;
    }

    uint32_t addr = (1U << 31) |
                    (((uint32_t)PciId->Bus & 0xFFU) << 16) |
                    (((uint32_t)PciId->Device & 0x1FU) << 11) |
                    (((uint32_t)PciId->Function & 0x07U) << 8) |
                    (Reg & ~3U);
    mnix_outl(0xCF8U, addr);

    if (Width == 32) {
        mnix_outl(0xCFCU, (uint32_t)Value);
        return AE_OK;
    }

    uint32_t cur = mnix_inl(0xCFCU);
    uint32_t shift = (Reg & 3U) * 8U;
    if (Width == 8) {
        cur = (cur & ~(0xFFU << shift)) | (((uint32_t)Value & 0xFFU) << shift);
        mnix_outl(0xCFCU, cur);
        return AE_OK;
    }
    if (Width == 16) {
        cur = (cur & ~(0xFFFFU << shift)) | (((uint32_t)Value & 0xFFFFU) << shift);
        mnix_outl(0xCFCU, cur);
        return AE_OK;
    }
    return AE_BAD_PARAMETER;
}

/* --- Interrupts & Sleep --- */

ACPI_STATUS AcpiOsInstallInterruptHandler(UINT32 InterruptLevel,
                                         ACPI_OSD_HANDLER Handler,
                                         void *Context)
{
    (void)InterruptLevel;
    (void)Handler;
    (void)Context;
    return AE_OK;
}

ACPI_STATUS AcpiOsRemoveInterruptHandler(UINT32 InterruptLevel,
                                       ACPI_OSD_HANDLER Handler)
{
    (void)InterruptLevel;
    (void)Handler;
    return AE_OK;
}

ACPI_STATUS AcpiOsEnterSleep(UINT8 SleepState, UINT32 RegaValue, UINT32 RegbValue)
{
    (void)SleepState;
    (void)RegaValue;
    (void)RegbValue;
    return AE_OK;
}

/* --- Debugger & Disassembler Hooks --- */

ACPI_STATUS AcpiOsInitializeDebugger(void)
{
    return AE_OK;
}

void AcpiOsTerminateDebugger(void)
{
}

ACPI_STATUS AcpiOsWaitCommandReady(void)
{
    return AE_OK;
}

ACPI_STATUS AcpiOsNotifyCommandComplete(void)
{
    return AE_OK;
}

BOOLEAN AcpiOsReadable(void *Pointer, ACPI_SIZE Length)
{
    return (Pointer != NULL && Length > 0) ? TRUE : FALSE;
}

void MpSaveSerialInfo(void *Op, void *Resource, char *DeviceName)
{
    (void)Op;
    (void)Resource;
    (void)DeviceName;
}

void MpSaveGpioInfo(void *Op, void *Resource, char *DeviceName, UINT16 PinCount, UINT16 *PinList)
{
    (void)Op;
    (void)Resource;
    (void)DeviceName;
    (void)PinCount;
    (void)PinList;
}

ACPI_STATUS AcpiOsGetLine(char *Buffer, UINT32 BufferLength, UINT32 *BytesRead)
{
    if (!Buffer || BufferLength == 0U) {
        return AE_BAD_PARAMETER;
    }

    Buffer[0] = '\0';
    if (BytesRead) {
        *BytesRead = 0U;
    }

    return AE_NOT_IMPLEMENTED;
}

int printf(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    AcpiOsVprintf(fmt, args);
    va_end(args);
    return 0;
}