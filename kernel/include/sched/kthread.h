#pragma once

#include <common.h>
#include <util.h>
#include <sched/sched.h>

#define KTHREAD_NAME_MAX           32U
#define KTHREAD_DEFAULT_STACK_SIZE 16384U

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
    pid_t       pid;
};

struct kthread {
    task_t              task;
    tid_t               tid;
    pid_t               pid;
    enum kthread_state  state;
    bool                detached;
    bool                joined;
    char                name[KTHREAD_NAME_MAX];

    void               *(*start_routine)(void *arg);
    void               *arg;
    void               *retval;

    task_t             *joiner;
    struct kthread     *next;
};

void            kthread_subsys_init(void);
int             kthread_create(tid_t *tid_out,
                               const struct kthread_attr *attr,
                               void *(*start_routine)(void *),
                               void *arg);
void            kthread_exit(void *retval) __attribute__((noreturn));
int             kthread_join(tid_t tid, void **retval_out);
int             kthread_detach(tid_t tid);
void            kthread_yield(void);
struct kthread *kthread_self(void);