#pragma once

#include <common.h>
#include <sync/spinlock.h>

struct task;

struct mutex_waiter {
    struct task          *task;
    struct mutex_waiter  *next;
    bool                  woken;
};

typedef struct mutex {
    spinlock_t            guard;
    bool                  locked;
    struct task          *owner;
    struct mutex_waiter  *wait_head;
    struct mutex_waiter  *wait_tail;
} mutex_t;

#define MUTEX_INIT_STATIC() { \
    .guard = SPINLOCK_INIT_STATIC(), \
    .locked = false, \
    .owner = NULL, \
    .wait_head = NULL, \
    .wait_tail = NULL \
}

void mutex_init(mutex_t *m);
void mutex_lock(mutex_t *m);
bool mutex_trylock(mutex_t *m);
void mutex_unlock(mutex_t *m);