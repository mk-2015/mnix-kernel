#pragma once

#include <stddef.h>
#include <sync/spinlock.h>
#include <sched/sched.h>

struct sema_waiter {
    struct sched_entity *se;
    struct sema_waiter  *next;
};

struct semaphore {
    spinlock_t          lock;
    uint32_t            count;
    uint32_t            max_count;
    struct sema_waiter *wait_head;
    struct sema_waiter *wait_tail;
};

#define SEMAPHORE_INIT(init_val, max_val) { \
    .lock = SPINLOCK_INIT,                  \
    .count = (init_val),                    \
    .max_count = (max_val),                 \
    .wait_head = NULL,                      \
    .wait_tail = NULL                       \
}

void sema_init(struct semaphore *sem, uint32_t initial_units, uint32_t max_units);
int  sema_try_down(struct semaphore *sem, uint32_t units);
int  sema_down(struct semaphore *sem, uint32_t units);
void sema_up(struct semaphore *sem, uint32_t units);