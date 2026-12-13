#pragma once

#include <common.h>

typedef uint64_t sched_id_t;

enum sched_state {
    SCHED_UNUSED = 0,
    SCHED_RUNNABLE,
    SCHED_RUNNING,
    SCHED_BLOCKED,
    SCHED_ZOMBIE
};

struct sched_entity;

struct sched_ops {
    void (*on_exit)(struct sched_entity *se);
    void (*reap)(struct sched_entity *se);
};

struct sched_ctx {
    uint64_t r15;
    uint64_t r14;
    uint64_t r13;
    uint64_t r12;
    uint64_t rbx;
    uint64_t rbp;
    uint64_t rip;
};

struct sched_entity {
    sched_id_t              id;
    enum sched_state        state;
    bool                    is_idle;
    uint32_t                time_slice;
    uint32_t                slice_left;

    uint8_t                *stack_base;
    size_t                  stack_size;
    uint64_t                rsp;

    void                   *owner;
    const struct sched_ops *ops;

    uint64_t wakeup_ns;
    struct sched_entity *sleep_next;

    void (*entry)(void *);
    void *arg;

    struct sched_entity    *rq_next;
};

void                 sched_init(void);
void                 sched_entity_init(struct sched_entity *se,
                                       sched_id_t id,
                                       uint8_t *stack_base,
                                       size_t stack_size,
                                       void (*entry)(void *),
                                       void *arg,
                                       bool is_idle,
                                       void *owner,
                                       const struct sched_ops *ops);
void                 sched_enqueue(struct sched_entity *se);
void                 sched_yield(void);
void                 sched_block(enum sched_state block_state);
void                 sched_wake(struct sched_entity *se);
void                 sched_mark_zombie(struct sched_entity *se);
void                 sched_tick(void);
struct sched_entity *sched_current(void);
void                 sch_sleep(uint64_t ns);
void                 sched_loop(void) __attribute__((noreturn));
uint64_t             sched_now_ns(void);