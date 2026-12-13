#pragma once

#include <common.h>

#define ACPI_MACHINE_WIDTH          64
#define ACPI_USE_SYSTEM_INTTYPES    1
#define ACPI_USE_SYSTEM_STDDEF      1
#define ACPI_USE_LOCAL_CACHE        0
#define ACPI_LARGE_NAMESPACE_NODE

typedef void                       *ACPI_MUTEX;
typedef void                       *ACPI_SEMAPHORE;
typedef void                       *ACPI_SPINLOCK;
typedef uint64_t                    ACPI_CPU_FLAGS;
typedef uintptr_t                   ACPI_THREAD_ID;

#define ACPI_ACQUIRE_GLOBAL_LOCK(GLptr, Acq) ((void)(GLptr), (Acq) = true)
#define ACPI_RELEASE_GLOBAL_LOCK(GLptr, Acq) ((void)(GLptr), (void)(Acq))

#define ACPI_FLUSH_CPU_CACHE()      __asm__ __volatile__("wbinvd" ::: "memory")

typedef bool                        BOOLEAN;
typedef int8_t                      INT8;
typedef uint8_t                     UINT8;
typedef int16_t                     INT16;
typedef uint16_t                    UINT16;
typedef int32_t                     INT32;
typedef uint32_t                    UINT32;
typedef int64_t                     INT64;
typedef uint64_t                    UINT64;