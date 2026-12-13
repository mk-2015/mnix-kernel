#include <sched/sched.h>
#include <smp/smp.h>
#include <time.h>
#include <mm/heap.h>
#include <stddef.h>

#include <common.h>
#include <util.h>

_Static_assert(offsetof(task_t, rsp) == 32, "task_t.rsp offset mismatch in switch.S");

#ifndef SCHED_MAX_CPUS
#define SCHED_MAX_CPUS SMP_MAX_CPUS
#endif

#define IDLE_STACK_SIZE 8192U

struct rq {
    task_t        *head;
    task_t        *tail;
    task_t        *curr;
    task_t        *idle;
    task_t         idle_task;
    uint8_t        idle_stack[IDLE_STACK_SIZE] __attribute__((aligned(16)));
    bool           ready;
};

static volatile int g_sched_lock = 0;
static struct rq    g_runqueues[SCHED_MAX_CPUS];
static task_t      *g_sleep_head = NULL;
static task_t      *g_reap_head = NULL;

static inline void rq_lock(void)
{
    while (__atomic_test_and_set(&g_sched_lock, __ATOMIC_ACQUIRE)) {
        __asm__ volatile("pause");
    }
}

static inline void rq_unlock(void)
{
    __atomic_clear(&g_sched_lock, __ATOMIC_RELEASE);
}

static uint32_t sched_cpu_id(void)
{
    uint32_t idx = smp_this_cpu_index();
    return (idx < SCHED_MAX_CPUS) ? idx : 0U;
}

static struct rq *this_rq(void)
{
    uint32_t id = sched_cpu_id();
    if (id >= SCHED_MAX_CPUS) {
        id = 0U;
    }
    return &g_runqueues[id];
}

task_t *sched_current_task(void)
{
    return this_rq()->curr;
}

static void rq_push_locked(struct rq *rq, task_t *t)
{
    if (!rq || !t || t->is_idle || t->state != TASK_RUNNING) {
        return;
    }

    for (task_t *it = rq->head; it; it = it->rq_next) {
        if (it == t) {
            return;
        }
    }

    t->rq_next = NULL;
    if (!rq->tail) {
        rq->head = t;
        rq->tail = t;
    } else {
        rq->tail->rq_next = t;
        rq->tail = t;
    }
}

static task_t *rq_pop_locked(struct rq *rq)
{
    if (!rq || !rq->head) {
        return NULL;
    }

    task_t *t = rq->head;
    rq->head = t->rq_next;
    if (!rq->head) {
        rq->tail = NULL;
    }
    t->rq_next = NULL;
    return t;
}

static void reap_push_locked(task_t *t, const task_t *curr)
{
    if (!t || t->is_idle || t == curr) {
        return;
    }

    for (task_t *it = g_reap_head; it; it = it->reap_next) {
        if (it == t) {
            return;
        }
    }

    t->reap_next = g_reap_head;
    g_reap_head = t;
}

static void reap_drain_locked(const task_t *curr)
{
    task_t *cur = g_reap_head;
    g_reap_head = NULL;

    while (cur) {
        task_t *next = cur->reap_next;
        cur->reap_next = NULL;

        if (cur != curr && cur->on_cpu < 0 && cur->state == TASK_ZOMBIE) {
            if (cur->ops && cur->ops->reap) {
                cur->ops->reap(cur);
            } else if (cur->stack_base) {
                kfree(cur->stack_base);
                cur->stack_base = NULL;
            }
            cur->stack_size = 0;
            cur->state = TASK_UNUSED;
        } else if (cur->state == TASK_ZOMBIE) {
            cur->reap_next = g_reap_head;
            g_reap_head = cur;
        }

        cur = next;
    }
}

static void task_trampoline(void)
{
    task_t *self = sched_current_task();
    if (self && self->entry) {
        self->entry(self->arg);
    }
    if (self && self->ops && self->ops->on_exit) {
        self->ops->on_exit(self);
    }

    task_mark_zombie(self);
    sched_yield();

    for (;;) {
        __asm__ volatile("hlt");
    }
}

void task_init(task_t *t,
               pid_t pid,
               uint8_t *stack_base,
               size_t stack_size,
               void (*entry)(void *),
               void *arg,
               bool is_idle,
               void *owner,
               const struct task_ops *ops)
{
    if (!t) {
        return;
    }

    t->pid = pid;
    t->tid = pid;
    t->state = is_idle ? TASK_RUNNING : TASK_UNUSED;
    t->is_idle = is_idle;
    t->on_cpu = -1;
    t->cpu_affinity = -1;
    t->time_slice = 4U;
    t->slice_left = 4U;
    t->vruntime_ns = 0ULL;
    t->wakeup_ns = 0ULL;
    t->stack_base = stack_base;
    t->stack_size = stack_size;
    t->entry = entry;
    t->arg = arg;
    t->owner = owner;
    t->ops = ops;
    t->rq_next = NULL;
    t->sleep_next = NULL;
    t->reap_next = NULL;

    if (stack_base && stack_size >= sizeof(struct task_context) + 16U) {
        uintptr_t sp = ((uintptr_t)stack_base + stack_size) & ~15ULL;
        sp -= sizeof(struct task_context);
        struct task_context *ctx = (struct task_context *)sp;
        ctx->r15 = 0;
        ctx->r14 = 0;
        ctx->r13 = (uint64_t)(uintptr_t)entry;
        ctx->r12 = (uint64_t)(uintptr_t)arg;
        ctx->rbx = 0;
        ctx->rbp = 0;
        ctx->rip = (uint64_t)(uintptr_t)task_trampoline;
        t->rsp = (uint64_t)sp;
    } else {
        t->rsp = 0;
    }
}

void schedule(void)
{
    rq_lock();

    uint32_t cpu_id = sched_cpu_id();
    struct rq *rq = &g_runqueues[cpu_id];
    task_t *prev = rq->curr;

    reap_drain_locked(prev);

    if (prev) {
        prev->on_cpu = -1;
        if (prev->state == TASK_RUNNING && !prev->is_idle) {
            rq_push_locked(rq, prev);
        }
    }

    task_t *next = rq_pop_locked(rq);
    if (!next) {
        next = rq->idle;
    }

    next->on_cpu = (int)cpu_id;
    next->slice_left = next->time_slice;
    next->state = TASK_RUNNING;
    rq->curr = next;

    rq_unlock();

    if (prev && next && prev != next) {
        task_switch_arch(prev, next);
    }
}

static void sched_init_cpu_slot(uint32_t cpu_idx, pid_t idle_pid)
{
    if (cpu_idx >= SCHED_MAX_CPUS) {
        return;
    }

    struct rq *rq = &g_runqueues[cpu_idx];
    if (rq->ready) {
        return;
    }

    task_init(&rq->idle_task,
              idle_pid,
              rq->idle_stack,
              sizeof(rq->idle_stack),
              NULL,
              NULL,
              true,
              NULL,
              NULL);
    rq->idle_task.state = TASK_RUNNING;
    rq->idle_task.on_cpu = (int)cpu_idx;
    rq->idle = &rq->idle_task;
    rq->curr = &rq->idle_task;
    rq->head = NULL;
    rq->tail = NULL;
    rq->ready = true;
}

void sched_init(void)
{
    sched_init_cpu_slot(0U, 0);
}

void sched_ap_init(uint32_t cpu_idx)
{
    rq_lock();
    sched_init_cpu_slot(cpu_idx, (pid_t)cpu_idx);
    rq_unlock();
}

void sched_enqueue(task_t *t)
{
    if (!t || t->is_idle || t->state != TASK_RUNNING) {
        return;
    }

    rq_lock();
    rq_push_locked(this_rq(), t);
    rq_unlock();
}

void sched_yield(void)
{
    schedule();
}

void sched_block(enum task_state block_state)
{
    if (block_state != TASK_INTERRUPTIBLE && block_state != TASK_UNINTERRUPTIBLE) {
        block_state = TASK_INTERRUPTIBLE;
    }

    rq_lock();
    task_t *curr = this_rq()->curr;
    if (curr && !curr->is_idle) {
        curr->state = block_state;
    }
    rq_unlock();

    schedule();
}

void try_to_wake_up(task_t *t)
{
    if (!t || t->is_idle) {
        return;
    }

    rq_lock();
    if (t->state == TASK_INTERRUPTIBLE || t->state == TASK_UNINTERRUPTIBLE) {
        t->state = TASK_RUNNING;
        t->wakeup_ns = 0ULL;
        rq_push_locked(this_rq(), t);
    }
    rq_unlock();
}

void task_mark_zombie(task_t *t)
{
    if (!t || t->is_idle) {
        return;
    }

    rq_lock();
    t->state = TASK_ZOMBIE;
    reap_push_locked(t, this_rq()->curr);
    rq_unlock();
}

static void wake_expired_sleepers_locked(uint64_t now_ns, struct rq *rq)
{
    task_t **pp = &g_sleep_head;
    while (*pp) {
        task_t *t = *pp;
        if (now_ns >= t->wakeup_ns) {
            *pp = t->sleep_next;
            t->sleep_next = NULL;
            t->wakeup_ns = 0ULL;
            if (!t->is_idle &&
                (t->state == TASK_INTERRUPTIBLE || t->state == TASK_UNINTERRUPTIBLE)) {
                t->state = TASK_RUNNING;
                rq_push_locked(rq, t);
            }
        } else {
            pp = &t->sleep_next;
        }
    }
}

void sched_tick(void)
{
    bool need_resched = false;

    rq_lock();
    struct rq *rq = this_rq();
    wake_expired_sleepers_locked(timer_now_ns(), rq);

    task_t *curr = rq->curr;
    if (!curr || curr->is_idle) {
        need_resched = (rq->head != NULL);
    } else if (curr->slice_left > 1U) {
        curr->slice_left--;
    } else {
        need_resched = true;
    }
    rq_unlock();

    if (need_resched) {
        schedule();
    }
}

uint64_t sched_now_ns(void)
{
    return timer_now_ns();
}

static void sleep_insert_locked(task_t *t, uint64_t wakeup_ns)
{
    if (!t || t->is_idle) {
        return;
    }

    t->wakeup_ns = wakeup_ns;

    for (task_t *it = g_sleep_head; it; it = it->sleep_next) {
        if (it == t) {
            return;
        }
    }

    t->sleep_next = g_sleep_head;
    g_sleep_head = t;
}

void schedule_timeout_ns(uint64_t ns)
{
    if (ns == 0ULL) {
        sched_yield();
        return;
    }

    rq_lock();
    task_t *self = this_rq()->curr;
    if (!self || self->is_idle) {
        rq_unlock();
        return;
    }

    uint64_t now = timer_now_ns();
    uint64_t deadline = (ns > UINT64_MAX - now) ? UINT64_MAX : (now + ns);
    self->state = TASK_INTERRUPTIBLE;
    sleep_insert_locked(self, deadline);
    rq_unlock();

    schedule();
}

void sch_sleep(uint64_t ns)
{
    schedule_timeout_ns(ns);
}

void sched_loop(void)
{
    for (;;) {
        rq_lock();
        struct rq *rq = this_rq();
        wake_expired_sleepers_locked(timer_now_ns(), rq);
        reap_drain_locked(rq->curr);
        bool has_work = (rq->head != NULL);
        rq_unlock();

        if (has_work) {
            schedule();
        } else {
            __asm__ volatile("hlt");
        }
    }
}