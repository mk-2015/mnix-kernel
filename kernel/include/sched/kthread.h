#pragma once

#include <common.h>
#include <util.h>
#include <sched/sched.h>

#define KTHREAD_NAME_MAX 32U
#define KTHREAD_DEFAULT_STACK_SIZE 16384U

typedef uint64_t ktid_t;

enum kthread_state {
    KTHREAD_UNUSED = 0,
    KTHREAD_RUNNABLE,
    KTHREAD_RUNNING,
    KTHREAD_BLOCKED,
    KTHREAD_JOINABLE_ZOMBIE,
    KTHREAD_DETACHED_ZOMBIE
};

struct kthread_attr {
    const char *name;
    size_t      stack_size;
    bool        detached;
};

struct kthread {
    struct sched_entity se;
    ktid_t              tid;
    enum kthread_state  state;
    bool                detached;
    bool                joined;
    char                name[KTHREAD_NAME_MAX];

    void *(*start_routine)(void *arg);
    void               *arg;
    void               *retval;

    struct sched_entity *joiner;
    struct kthread      *next;
};

void            kthread_subsys_init(void);
int             kthread_create(ktid_t *tid_out,
                               const struct kthread_attr *attr,
                               void *(*start_routine)(void *),
                               void *arg);
void            kthread_exit(void *retval) __attribute__((noreturn));
int             kthread_join(ktid_t tid, void **retval_out);
int             kthread_detach(ktid_t tid);
void            kthread_yield(void);
struct kthread *kthread_self(void);