#include <sync/semaphore.h>
#include <sched/kthread.h>
#include <mm/heap.h>

void sema_init(struct semaphore *sem, uint32_t initial_units, uint32_t max_units)
{
    if (!sem) {
        return;
    }
    sem->lock = (spinlock_t)SPINLOCK_INIT;
    sem->max_count = (max_units == 0U) ? 1U : max_units;
    sem->count = (initial_units > sem->max_count) ? sem->max_count : initial_units;
    sem->wait_head = NULL;
    sem->wait_tail = NULL;
}

int sema_try_down(struct semaphore *sem, uint32_t units)
{
    if (!sem || units == 0U || units > sem->max_count) {
        return -1;
    }

    uint64_t flags = (uint64_t)spin_lock_irqsave(&sem->lock);
    if (sem->count >= units) {
        sem->count -= units;
        spin_unlock_irqrestore(&sem->lock, flags);
        return 0;
    }
    spin_unlock_irqrestore(&sem->lock, flags);
    return -1;
}

int sema_down(struct semaphore *sem, uint32_t units)
{
    if (!sem || units == 0U || units > sem->max_count) {
        return -1;
    }

    struct kthread *self = kthread_self();
    if (!self) {
        /* Early boot / non-kthread fallback: spin with yield */
        for (;;) {
            if (sema_try_down(sem, units) == 0) {
                return 0;
            }
            sched_yield();
        }
    }

    struct sema_waiter waiter = {
        .se = &self->se,
        .next = NULL
    };

    for (;;) {
        uint64_t flags = (uint64_t)spin_lock_irqsave(&sem->lock);
        if (sem->count >= units) {
            sem->count -= units;
            spin_unlock_irqrestore(&sem->lock, flags);
            return 0;
        }

        waiter.next = NULL;
        if (sem->wait_tail) {
            sem->wait_tail->next = &waiter;
            sem->wait_tail = &waiter;
        } else {
            sem->wait_head = &waiter;
            sem->wait_tail = &waiter;
        }

        /* Mark blocked before releasing lock so a concurrent sema_up
           either unlinks us and wakes us or sees us queued */
        self->se.state = SCHED_BLOCKED;
        spin_unlock_irqrestore(&sem->lock, flags);

        sched_yield();

        /* Remove waiter if still queued on spurious wakeup */
        flags = (uint64_t)spin_lock_irqsave(&sem->lock);
        struct sema_waiter **cur = &sem->wait_head;
        struct sema_waiter *prev = NULL;
        while (*cur) {
            if (*cur == &waiter) {
                if (sem->wait_tail == &waiter) {
                    sem->wait_tail = prev;
                }
                *cur = waiter.next;
                break;
            }
            prev = *cur;
            cur = &(*cur)->next;
        }
        spin_unlock_irqrestore(&sem->lock, flags);
    }
}

void sema_up(struct semaphore *sem, uint32_t units)
{
    if (!sem || units == 0U) {
        return;
    }

    uint64_t flags = (uint64_t)spin_lock_irqsave(&sem->lock);
    uint64_t next_count = (uint64_t)sem->count + (uint64_t)units;
    sem->count = (next_count > sem->max_count) ? sem->max_count : (uint32_t)next_count;

    while (sem->wait_head && sem->count > 0U) {
        struct sema_waiter *w = sem->wait_head;
        sem->wait_head = w->next;
        if (!sem->wait_head) {
            sem->wait_tail = NULL;
        }
        w->next = NULL;
        if (w->se) {
            sched_wake(w->se);
        }
    }
    spin_unlock_irqrestore(&sem->lock, flags);
}