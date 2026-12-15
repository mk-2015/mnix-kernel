#pragma once

typedef int pid_t;
typedef unsigned long long tid_t;

#include <common.h>

#define SCHED_NICE_MIN          (-20)
#define SCHED_NICE_MAX          19
#define SCHED_NICE_DEFAULT      0
#define SCHED_NICE_0_WEIGHT     1024ULL

enum task_state {
    TASK_UNUSED = 0,
    TASK_RUNNING,
    TASK_INTERRUPTIBLE,
    TASK_UNINTERRUPTIBLE,
    TASK_ZOMBIE,
    TASK_DEAD
};

struct task_context {
    uint64_t r15;
    uint64_t r14;
    uint64_t r13;
    uint64_t r12;
    uint64_t rbx;
    uint64_t rbp;
    uint64_t rip;
};

struct task;

struct task_ops {
    void (*on_exit)(struct task *self);
    void (*reap)(struct task *self);
};

typedef struct task {
    pid_t                  pid;          /* offset 0  (4 bytes) */
    int                    on_cpu;       /* offset 4  (4 bytes) */
    tid_t                  tid;          /* offset 8  (8 bytes) */
    enum task_state        state;        /* offset 16 (4 bytes) */
    int                    cpu_affinity; /* offset 20 (4 bytes) */
    int                    nice;         /* offset 24 (4 bytes) */
    bool                   is_idle;      /* offset 28 (1 byte + 3 pad -> 32) */
    uint64_t               rsp;          /* offset 32 (8 bytes) */

    uint64_t               weight;
    uint8_t               *stack_base;
    size_t                 stack_size;

    uint32_t               time_slice;
    uint32_t               slice_left;
    uint64_t               slice_ns;
    uint64_t               vruntime_ns;
    uint64_t               vdeadline_ns;
    uint64_t               wakeup_ns;

    void                 (*entry)(void *arg);
    void                  *arg;
    void                  *owner;
    const struct task_ops *ops;

    struct task           *rq_next;
    struct task           *sleep_next;
    struct task           *reap_next;

    bool                   kmode;
} task_t;

void     sched_init(void);
void     sched_ap_init(uint32_t cpu_idx);
void     sched_loop(void);
void     sched_tick(void);
void     schedule(void);
void     sched_yield(void);
void     sched_block(enum task_state block_state);
void     try_to_wake_up(task_t *t);
void     task_mark_zombie(task_t *t);
void     sched_enqueue(task_t *t);
task_t  *sched_current_task(void);
uint64_t sched_now_ns(void);
void     schedule_timeout_ns(uint64_t ns);
void     sch_sleep(uint64_t ns);

void     sched_set_nice(task_t *t, int nice);

void task_init(task_t *t,
               pid_t pid,
               uint8_t *stack_base,
               size_t stack_size,
               void (*entry)(void *),
               void *arg,
               bool is_idle,
               void *owner,
               const struct task_ops *ops);

extern void task_switch_arch(task_t *prev, task_t *next);