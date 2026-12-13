#pragma once

typedef __INT8_TYPE__    int8_t;
typedef __UINT8_TYPE__   uint8_t;
typedef __INT16_TYPE__   int16_t;
typedef __UINT16_TYPE__  uint16_t;
typedef __INT32_TYPE__   int32_t;
typedef __UINT32_TYPE__  uint32_t;
typedef __INT64_TYPE__   int64_t;
typedef __UINT64_TYPE__  uint64_t;

typedef _Bool            bool;
#define true             ((bool)1)
#define false            ((bool)0)

typedef __SIZE_TYPE__    size_t;
typedef __PTRDIFF_TYPE__ ssize_t;
typedef __INTPTR_TYPE__  intptr_t;
typedef __UINTPTR_TYPE__ uintptr_t;

#define NULL             ((void *)0)

#define MNIX_STR_IMPL(x) #x
#define MNIX_STR(x) MNIX_STR_IMPL(x)

#define BUG(m) do { \
    kprintf(CRITICAL, "bug at " __FILE__ ":" MNIX_STR(__LINE__) ": %s\n", (m)); \
} while (0)

void halt(void);
void disable_interrupts(void);
void enable_interrupts(void);
uint8_t inb(uint16_t port);
void outb(uint16_t port, uint8_t value);
uint16_t inw(uint16_t port);
void outw(uint16_t port, uint16_t value);
uint32_t inl(uint16_t port);
void outl(uint16_t port, uint32_t value);
void insb(uint16_t port, void *addr, size_t count);
void outsb(uint16_t port, const void *addr, size_t count);
void insw(uint16_t port, void *addr, size_t count);
void outsw(uint16_t port, const void *addr, size_t count);
void insl(uint16_t port, void *addr, size_t count);
void outsl(uint16_t port, const void *addr, size_t count);
void io_wait(void);
void cpu_relax(void);
#define asmpause do { cpu_relax(); } while (0)
uint64_t read_cr0(void);
void write_cr0(uint64_t val);
uint64_t read_cr2(void);
uint64_t read_cr3(void);
void write_cr3(uint64_t val);
uint64_t read_cr4(void);
void write_cr4(uint64_t val);
uint64_t rdmsr(uint32_t msr);
void wrmsr(uint32_t msr, uint64_t val);