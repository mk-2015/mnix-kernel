#include <common.h>

void halt(void) 
{
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

void disable_interrupts(void) 
{
    __asm__ volatile ("cli");
}

void enable_interrupts(void)
{
    __asm__ volatile ("sti");
}

void io_wait(void)
{
    outb(0x80, 0);
}

void cpu_relax(void)
{
    __asm__ volatile ("pause");
}

uint64_t read_cr0(void)
{
    uint64_t val;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(val));
    return val;
}

void write_cr0(uint64_t val)
{
    __asm__ volatile ("mov %0, %%cr0" : : "r"(val) : "memory");
}

uint64_t read_cr2(void)
{
    uint64_t val;
    __asm__ volatile ("mov %%cr2, %0" : "=r"(val));
    return val;
}

uint64_t read_cr3(void)
{
    uint64_t val;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(val));
    return val;
}

void write_cr3(uint64_t val)
{
    __asm__ volatile ("mov %0, %%cr3" : : "r"(val) : "memory");
}

uint64_t read_cr4(void)
{
    uint64_t val;
    __asm__ volatile ("mov %%cr4, %0" : "=r"(val));
    return val;
}

void write_cr4(uint64_t val)
{
    __asm__ volatile ("mov %0, %%cr4" : : "r"(val) : "memory");
}

uint64_t rdmsr(uint32_t msr)
{
    uint32_t low, high;
    __asm__ volatile ("rdmsr" : "=a"(low), "=d"(high) : "c"(msr));
    return ((uint64_t)high << 32) | low;
}

void wrmsr(uint32_t msr, uint64_t val)
{
    uint32_t low = (uint32_t)val;
    uint32_t high = (uint32_t)(val >> 32);
    __asm__ volatile ("wrmsr" : : "c"(msr), "a"(low), "d"(high) : "memory");
}

uint8_t inb(uint16_t port) 
{
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

void outb(uint16_t port, uint8_t value) 
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

uint16_t inw(uint16_t port) 
{
    uint16_t value;
    __asm__ volatile ("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

void outw(uint16_t port, uint16_t value) 
{
    __asm__ volatile ("outw %0, %1" : : "a"(value), "Nd"(port));
}

uint32_t inl(uint16_t port) 
{
    uint32_t value;
    __asm__ volatile ("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

void outl(uint16_t port, uint32_t value) 
{
    __asm__ volatile ("outl %0, %1" : : "a"(value), "Nd"(port));
}

void insb(uint16_t port, void *addr, size_t count) {
    __asm__ __volatile__ (
        "cld\n\t"
        "rep insb"
        : "+D" (addr), "+c" (count)
        : "d" (port)
        : "memory"
    );
}

void insw(uint16_t port, void *addr, size_t count) {
    __asm__ __volatile__ (
        "cld\n\t"
        "rep insw"
        : "+D" (addr), "+c" (count)
        : "d" (port)
        : "memory"
    );
}

void insl(uint16_t port, void *addr, size_t count) {
    __asm__ __volatile__ (
        "cld\n\t"
        "rep insl"
        : "+D" (addr), "+c" (count)
        : "d" (port)
        : "memory"
    );
}

void outsb(uint16_t port, const void *addr, size_t count) {
    __asm__ __volatile__ (
        "cld\n\t"
        "rep outsb"
        : "+S" (addr), "+c" (count)
        : "d" (port)
        : "memory"
    );
}

void outsw(uint16_t port, const void *addr, size_t count) {
    __asm__ __volatile__ (
        "cld\n\t"
        "rep outsw"
        : "+S" (addr), "+c" (count)
        : "d" (port)
        : "memory"
    );
}

void outsl(uint16_t port, const void *addr, size_t count) {
    __asm__ __volatile__ (
        "cld\n\t"
        "rep outsl"
        : "+S" (addr), "+c" (count)
        : "d" (port)
        : "memory"
    );
}