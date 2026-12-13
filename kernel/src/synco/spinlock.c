#include <sync/spinlock.h>

static inline void cpu_pause(void)
{
    __asm__ volatile ("pause" ::: "memory");
}

static inline uint64_t get_rflags(void)
{
    uint64_t rflags;
    __asm__ volatile ("pushfq; popq %0" : "=r"(rflags) :: "memory");
    return rflags;
}

static inline void cli(void)
{
    __asm__ volatile ("cli" ::: "memory");
}

static inline void sti(void)
{
    __asm__ volatile ("sti" ::: "memory");
}

void spin_lock(spinlock_t *lock)
{
    while (__atomic_exchange_n(&lock->locked, 1, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&lock->locked, __ATOMIC_RELAXED)) {
            cpu_pause();
        }
    }
}

void spin_unlock(spinlock_t *lock)
{
    __atomic_store_n(&lock->locked, 0, __ATOMIC_RELEASE);
}

bool spin_trylock(spinlock_t *lock)
{
    return __atomic_exchange_n(&lock->locked, 1, __ATOMIC_ACQUIRE) == 0;
}

uint64_t spin_lock_irqsave(spinlock_t *lock)
{
    uint64_t flags = get_rflags();
    cli();
    spin_lock(lock);
    return flags;
}

void spin_unlock_irqrestore(spinlock_t *lock, uint64_t flags)
{
    spin_unlock(lock);
    if (flags & 0x200) { /* Check IF bit */
        sti();
    }
}
