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

#define IDLE_STACK_SIZE          8192U
#define EEVDF_BASE_SLICE_NS      4000000ULL  /* 4 ms nominal slice */
#define EEVDF_MIN_SLICE_NS       1000000ULL  /* 1 ms minimum slice */
#define EEVDF_GRANULARITY_NS     1000000ULL  /* 1 ms preemption threshold */
#define EEVDF_LAG_CAP_NS         8000000ULL  /* 8 ms max sleeper lag credit */

/* Linux-style nice (-20..+19) weight table indexed by (nice + 20) */
static const uint64_t g_prio_to_weight[40] = {
 /* -20 */ 88761ULL, 71755ULL, 56483ULL, 46273ULL, 36291ULL,
 /* -15 */ 29154ULL, 23254ULL, 18705ULL, 14949ULL, 11916ULL,
 /* -10 */  9548ULL,  7620ULL,  6100ULL,  4904ULL,  3906ULL,
 /*  -5 */  3121ULL,  2501ULL,  1991ULL,  1586ULL,  1277ULL,
 /*   0 */  1024ULL,   820ULL,   655ULL,   526ULL,   423ULL,
 /*   5 */   335ULL,   272ULL,   215ULL,   172ULL,   137ULL,
 /*  10 */   110ULL,    87ULL,    70ULL,    56ULL,    45ULL,
 /*  15 */    36ULL,    29ULL,    23ULL,    18ULL,    15ULL
};

struct rq {
    volatile int   lock;
    uint32_t       cpu_id;
    uint32_t       nr_running;
    uint64_t       total_weight;
    task_t        *head;
    task_t        *curr;
    task_t        *idle;
    uint64_t       min_vruntime_ns;
    uint64_t       avg_vruntime_ns;
    uint64_t       last_acct_ns;
    task_t         idle_task;
    uint8_t        idle_stack[IDLE_STACK_SIZE] __attribute__((aligned(16)));
    bool           ready;
};

static volatile int g_aux_lock = 0;
static struct rq    g_runqueues[SCHED_MAX_CPUS];
static task_t      *g_sleep_head = NULL;
static task_t      *g_reap_head = NULL;

static inline void spin_acquire(volatile int *lock)
{
    while (__atomic_test_and_set(lock, __ATOMIC_ACQUIRE)) {
        __asm__ volatile("pause");
    }
}

static inline void spin_release(volatile int *lock)
{
    __atomic_clear(lock, __ATOMIC_RELEASE);
}

static inline void rq_lock(struct rq *rq)
{
    spin_acquire(&rq->lock);
}

static inline void rq_unlock(struct rq *rq)
{
    spin_release(&rq->lock);
}

/* Lock two runqueues in deterministic index order to avoid AB-BA deadlock */
static void double_rq_lock(struct rq *a, struct rq *b)
{
    if (!a || a == b) {
        if (a) {
            rq_lock(a);
        }
        return;
    }
    if (!b) {
        rq_lock(a);
        return;
    }

    if (a->cpu_id < b->cpu_id) {
        rq_lock(a);
        rq_lock(b);
    } else {
        rq_lock(b);
        rq_lock(a);
    }
}

static void double_rq_unlock(struct rq *a, struct rq *b)
{
    if (!a || a == b) {
        if (a) {
            rq_unlock(a);
        }
        return;
    }
    if (!b) {
        rq_unlock(a);
        return;
    }

    if (a->cpu_id < b->cpu_id) {
        rq_unlock(b);
        rq_unlock(a);
    } else {
        rq_unlock(a);
        rq_unlock(b);
    }
}

static inline void aux_lock(void)
{
    spin_acquire(&g_aux_lock);
}

static inline void aux_unlock(void)
{
    spin_release(&g_aux_lock);
}

static uint32_t sched_cpu_id(void)
{
    uint32_t idx = smp_this_cpu_index();
    return (idx < SCHED_MAX_CPUS) ? idx : 0U;
}

static struct rq *rq_for_cpu(uint32_t cpu_idx)
{
    if (cpu_idx >= SCHED_MAX_CPUS) {
        cpu_idx = 0U;
    }
    return &g_runqueues[cpu_idx];
}

static struct rq *this_rq(void)
{
    return rq_for_cpu(sched_cpu_id());
}

static uint64_t nice_to_weight(int nice)
{
    if (nice < SCHED_NICE_MIN) {
        nice = SCHED_NICE_MIN;
    } else if (nice > SCHED_NICE_MAX) {
        nice = SCHED_NICE_MAX;
    }
    return g_prio_to_weight[nice + 20];
}

static uint64_t calc_delta_vruntime(uint64_t delta_ns, uint64_t weight)
{
    if (delta_ns == 0ULL) {
        return 0ULL;
    }
    if (weight == 0ULL) {
        weight = SCHED_NICE_0_WEIGHT;
    }
    /* Avoid overflow on large deltas */
    if (delta_ns > (UINT64_MAX / SCHED_NICE_0_WEIGHT)) {
        return (delta_ns / weight) * SCHED_NICE_0_WEIGHT;
    }
    return (delta_ns * SCHED_NICE_0_WEIGHT) / weight;
}

static uint64_t calc_task_slice_ns(const struct rq *rq, const task_t *t)
{
    uint64_t w = (t && t->weight > 0ULL) ? t->weight : SCHED_NICE_0_WEIGHT;
    uint64_t total_w = (rq && rq->total_weight > 0ULL) ? (rq->total_weight + w) : w;
    uint64_t slice = (EEVDF_BASE_SLICE_NS * w) / total_w;
    if (slice < EEVDF_MIN_SLICE_NS) {
        slice = EEVDF_MIN_SLICE_NS;
    }
    return slice;
}

static void eevdf_update_deadline(struct rq *rq, task_t *t)
{
    if (!t || t->is_idle) {
        return;
    }
    uint64_t slice = calc_task_slice_ns(rq, t);
    t->slice_ns = slice;
    uint64_t vslice = calc_delta_vruntime(slice, t->weight);
    t->vdeadline_ns = (t->vruntime_ns > UINT64_MAX - vslice)
                          ? UINT64_MAX
                          : (t->vruntime_ns + vslice);
}

static void eevdf_update_avg_vruntime_locked(struct rq *rq)
{
    if (!rq) {
        return;
    }
    if (rq->nr_running == 0U && (!rq->curr || rq->curr->is_idle)) {
        rq->avg_vruntime_ns = rq->min_vruntime_ns;
        return;
    }

    uint64_t sum = 0ULL;
    uint64_t cnt = 0ULL;
    for (task_t *it = rq->head; it; it = it->rq_next) {
        sum += it->vruntime_ns;
        cnt++;
    }
    if (rq->curr && !rq->curr->is_idle && rq->curr->state == TASK_RUNNING) {
        sum += rq->curr->vruntime_ns;
        cnt++;
    }
    if (cnt > 0ULL) {
        rq->avg_vruntime_ns = sum / cnt;
    }
}

static struct rq *select_wakeup_rq_locked(const task_t *t, uint32_t local_cpu)
{
    if (t && t->cpu_affinity >= 0) {
        uint32_t aff = (uint32_t)t->cpu_affinity;
        if (aff < SCHED_MAX_CPUS && g_runqueues[aff].ready) {
            return &g_runqueues[aff];
        }
    }

    /* Pick least-loaded ready CPU when multiple cores are online */
    uint32_t best_cpu = local_cpu;
    uint32_t best_load = UINT32_MAX;
    for (uint32_t i = 0U; i < SCHED_MAX_CPUS; i++) {
        if (!g_runqueues[i].ready) {
            continue;
        }
        uint32_t load = g_runqueues[i].nr_running;
        if (g_runqueues[i].curr && !g_runqueues[i].curr->is_idle) {
            load++;
        }
        if (load < best_load) {
            best_load = load;
            best_cpu = i;
        }
    }
    return rq_for_cpu(best_cpu);
}

task_t *sched_current_task(void)
{
    return this_rq()->curr;
}

/* Caller holds `rq->lock` */
static void rq_enqueue_locked(struct rq *rq, task_t *t, bool is_wakeup)
{
    if (!rq || !t || t->is_idle || t->state != TASK_RUNNING) {
        return;
    }

    for (task_t *it = rq->head; it; it = it->rq_next) {
        if (it == t) {
            return;
        }
    }

    if (is_wakeup) {
        /* Clamp sleeper lag credit to EEVDF_LAG_CAP_NS behind min_vruntime */
        uint64_t floor_vr = (rq->min_vruntime_ns > EEVDF_LAG_CAP_NS)
                                ? (rq->min_vruntime_ns - EEVDF_LAG_CAP_NS)
                                : 0ULL;
        if (t->vruntime_ns < floor_vr) {
            t->vruntime_ns = floor_vr;
        }
    } else if (t->vruntime_ns < rq->min_vruntime_ns) {
        t->vruntime_ns = rq->min_vruntime_ns;
    }

    eevdf_update_deadline(rq, t);

    t->rq_next = rq->head;
    rq->head = t;
    rq->nr_running++;
    rq->total_weight += (t->weight > 0ULL) ? t->weight : SCHED_NICE_0_WEIGHT;
    eevdf_update_avg_vruntime_locked(rq);
}

/* Caller holds `rq->lock` */
static task_t *rq_unlink_task_locked(struct rq *rq, task_t *target)
{
    if (!rq || !target) {
        return NULL;
    }

    task_t **pp = &rq->head;
    while (*pp) {
        if (*pp == target) {
            *pp = target->rq_next;
            target->rq_next = NULL;
            if (rq->nr_running > 0U) {
                rq->nr_running--;
            }
            uint64_t w = (target->weight > 0ULL) ? target->weight : SCHED_NICE_0_WEIGHT;
            rq->total_weight = (rq->total_weight >= w) ? (rq->total_weight - w) : 0ULL;
            eevdf_update_avg_vruntime_locked(rq);
            return target;
        }
        pp = &(*pp)->rq_next;
    }
    return NULL;
}

/*
 * EEVDF pick: select an eligible task (vruntime <= avg_vruntime) with the
 * earliest virtual deadline (vdeadline_ns). If none is eligible, pick the
 * task with lowest vruntime_ns so progress continues monotonically.
 */
static task_t *rq_pick_next_locked(struct rq *rq)
{
    if (!rq || !rq->head) {
        return NULL;
    }

    task_t *best_elig = NULL;
    task_t *best_any = NULL;

    for (task_t *it = rq->head; it; it = it->rq_next) {
        if (!best_any || it->vruntime_ns < best_any->vruntime_ns) {
            best_any = it;
        }
        if (it->vruntime_ns <= rq->avg_vruntime_ns) {
            if (!best_elig || it->vdeadline_ns < best_elig->vdeadline_ns) {
                best_elig = it;
            }
        }
    }

    task_t *chosen = best_elig ? best_elig : best_any;
    rq_unlink_task_locked(rq, chosen);

    if (chosen && chosen->vruntime_ns > rq->min_vruntime_ns) {
        rq->min_vruntime_ns = chosen->vruntime_ns;
    }
    return chosen;
}

/* Account elapsed wall time on `rq` scaled by current task weight */
static void rq_account_curr_locked(struct rq *rq, uint64_t now_ns)
{
    if (!rq) {
        return;
    }

    if (rq->last_acct_ns == 0ULL) {
        rq->last_acct_ns = now_ns;
        return;
    }

    uint64_t delta_ns = (now_ns > rq->last_acct_ns) ? (now_ns - rq->last_acct_ns) : 0ULL;
    rq->last_acct_ns = now_ns;

    if (delta_ns == 0ULL) {
        return;
    }

    task_t *curr = rq->curr;
    if (curr && !curr->is_idle && curr->state == TASK_RUNNING) {
        uint64_t w = (curr->weight > 0ULL) ? curr->weight : SCHED_NICE_0_WEIGHT;
        uint64_t vdelta = calc_delta_vruntime(delta_ns, w);
        curr->vruntime_ns += vdelta;

        if (curr->slice_ns > delta_ns) {
            curr->slice_ns -= delta_ns;
        } else {
            curr->slice_ns = 0ULL;
        }

        if (curr->slice_left > 1U) {
            curr->slice_left--;
        } else {
            curr->slice_left = 0U;
        }

        if (curr->vruntime_ns > rq->min_vruntime_ns) {
            rq->min_vruntime_ns = curr->vruntime_ns;
        }
    } else if (!rq->head) {
        if (rq->min_vruntime_ns <= UINT64_MAX - delta_ns) {
            rq->min_vruntime_ns += delta_ns;
        }
    }

    eevdf_update_avg_vruntime_locked(rq);
}

/* Pull one non-pinned runnable task from the busiest other CPU into `dst_rq` */
static bool try_steal_task_locked(struct rq *dst_rq, uint32_t dst_cpu)
{
    uint32_t busiest_cpu = SCHED_MAX_CPUS;
    uint32_t busiest_nr = 1U; /* Only steal if another core has >= 2 queued tasks */

    for (uint32_t i = 0U; i < SCHED_MAX_CPUS; i++) {
        if (i == dst_cpu || !g_runqueues[i].ready) {
            continue;
        }
        if (g_runqueues[i].nr_running > busiest_nr) {
            busiest_nr = g_runqueues[i].nr_running;
            busiest_cpu = i;
        }
    }

    if (busiest_cpu >= SCHED_MAX_CPUS) {
        return false;
    }

    struct rq *src_rq = &g_runqueues[busiest_cpu];
    double_rq_lock(dst_rq, src_rq);

    task_t *victim = NULL;
    for (task_t *it = src_rq->head; it; it = it->rq_next) {
        if (!it->is_idle && it->state == TASK_RUNNING &&
            (it->cpu_affinity < 0 || it->cpu_affinity == (int)dst_cpu)) {
            victim = it;
            break;
        }
    }

    if (victim) {
        rq_unlink_task_locked(src_rq, victim);
        victim->vruntime_ns = dst_rq->min_vruntime_ns;
        rq_enqueue_locked(dst_rq, victim, false);
    }

    double_rq_unlock(dst_rq, src_rq);
    return (victim != NULL);
}

static void reap_push_locked(task_t *t, const task_t *curr)
{
    if (!t || t->is_idle || t == curr) {
        return;
    }

    aux_lock();
    for (task_t *it = g_reap_head; it; it = it->reap_next) {
        if (it == t) {
            aux_unlock();
            return;
        }
    }
    t->reap_next = g_reap_head;
    g_reap_head = t;
    aux_unlock();
}

static void reap_drain(const task_t *curr)
{
    aux_lock();
    task_t *cur = g_reap_head;
    g_reap_head = NULL;
    task_t *keep_head = NULL;
    aux_unlock();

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
            cur->reap_next = keep_head;
            keep_head = cur;
        }

        cur = next;
    }

    if (keep_head) {
        aux_lock();
        task_t *tail = keep_head;
        while (tail->reap_next) {
            tail = tail->reap_next;
        }
        tail->reap_next = g_reap_head;
        g_reap_head = keep_head;
        aux_unlock();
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

void sched_set_nice(task_t *t, int nice)
{
    if (!t) {
        return;
    }
    if (nice < SCHED_NICE_MIN) {
        nice = SCHED_NICE_MIN;
    } else if (nice > SCHED_NICE_MAX) {
        nice = SCHED_NICE_MAX;
    }

    int cpu = (t->on_cpu >= 0 && t->on_cpu < (int)SCHED_MAX_CPUS) ? t->on_cpu : (int)sched_cpu_id();
    struct rq *rq = rq_for_cpu((uint32_t)cpu);

    rq_lock(rq);
    uint64_t old_w = (t->weight > 0ULL) ? t->weight : SCHED_NICE_0_WEIGHT;
    t->nice = nice;
    t->weight = nice_to_weight(nice);
    if (t->rq_next || rq->head == t) {
        if (rq->total_weight >= old_w) {
            rq->total_weight = (rq->total_weight - old_w) + t->weight;
        }
        eevdf_update_deadline(rq, t);
        eevdf_update_avg_vruntime_locked(rq);
    }
    rq_unlock(rq);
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

    uint32_t cpu = sched_cpu_id();
    struct rq *rq = rq_for_cpu(cpu);

    rq_lock(rq);
    uint64_t base_vr = rq->min_vruntime_ns;
    rq_unlock(rq);

    t->pid = pid;
    t->tid = pid;
    t->state = is_idle ? TASK_RUNNING : TASK_UNUSED;
    t->is_idle = is_idle;
    t->on_cpu = -1;
    t->cpu_affinity = -1;
    t->nice = SCHED_NICE_DEFAULT;
    t->weight = SCHED_NICE_0_WEIGHT;
    t->time_slice = 4U;
    t->slice_left = 4U;
    t->slice_ns = EEVDF_BASE_SLICE_NS;
    t->vruntime_ns = base_vr;
    t->vdeadline_ns = base_vr + calc_delta_vruntime(EEVDF_BASE_SLICE_NS, SCHED_NICE_0_WEIGHT);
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
    t->kmode = true;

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
    uint32_t cpu_id = sched_cpu_id();
    struct rq *rq = rq_for_cpu(cpu_id);
    uint64_t now_ns = timer_now_ns();

    rq_lock(rq);
    task_t *prev = rq->curr;
    rq_account_curr_locked(rq, now_ns);

    if (prev) {
        prev->on_cpu = -1;
        if (prev->state == TASK_RUNNING && !prev->is_idle) {
            if (prev->cpu_affinity >= 0 && prev->cpu_affinity != (int)cpu_id) {
                uint32_t dst_id = (uint32_t)prev->cpu_affinity;
                if (dst_id < SCHED_MAX_CPUS && g_runqueues[dst_id].ready) {
                    struct rq *dst_rq = &g_runqueues[dst_id];
                    rq_unlock(rq);
                    double_rq_lock(rq, dst_rq);
                    rq_enqueue_locked(dst_rq, prev, false);
                    double_rq_unlock(rq, dst_rq);
                    rq_lock(rq);
                } else {
                    rq_enqueue_locked(rq, prev, false);
                }
            } else {
                rq_enqueue_locked(rq, prev, false);
            }
        }
    }

    task_t *next = rq_pick_next_locked(rq);
    rq_unlock(rq);

    if (!next) {
        try_steal_task_locked(rq, cpu_id);
        rq_lock(rq);
        next = rq_pick_next_locked(rq);
        if (!next) {
            next = rq->idle;
        }
        rq_unlock(rq);
    }

    reap_drain(prev);

    rq_lock(rq);
    next->on_cpu = (int)cpu_id;
    next->slice_left = next->time_slice;
    next->slice_ns = calc_task_slice_ns(rq, next);
    next->state = TASK_RUNNING;
    rq->curr = next;
    rq_unlock(rq);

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
    rq_lock(rq);
    if (rq->ready) {
        rq_unlock(rq);
        return;
    }

    rq->cpu_id = cpu_idx;
    rq->nr_running = 0U;
    rq->total_weight = 0ULL;
    rq->min_vruntime_ns = 0ULL;
    rq->avg_vruntime_ns = 0ULL;
    rq->last_acct_ns = timer_now_ns();
    rq->head = NULL;
    rq_unlock(rq);

    task_init(&rq->idle_task,
              idle_pid,
              rq->idle_stack,
              sizeof(rq->idle_stack),
              NULL,
              NULL,
              true,
              NULL,
              NULL);

    rq_lock(rq);
    rq->idle_task.state = TASK_RUNNING;
    rq->idle_task.on_cpu = (int)cpu_idx;
    rq->idle = &rq->idle_task;
    rq->curr = &rq->idle_task;
    rq->ready = true;
    rq_unlock(rq);
}

void sched_init(void)
{
    sched_init_cpu_slot(0U, 0);
}

void sched_ap_init(uint32_t cpu_idx)
{
    sched_init_cpu_slot(cpu_idx, (pid_t)cpu_idx);
}

void sched_enqueue(task_t *t)
{
    if (!t || t->is_idle || t->state != TASK_RUNNING) {
        return;
    }

    uint32_t local_cpu = sched_cpu_id();
    struct rq *dst = select_wakeup_rq_locked(t, local_cpu);
    rq_lock(dst);
    rq_enqueue_locked(dst, t, false);
    rq_unlock(dst);
}

void sched_yield(void)
{
    uint32_t cpu_id = sched_cpu_id();
    struct rq *rq = rq_for_cpu(cpu_id);

    rq_lock(rq);
    if (rq->curr && !rq->curr->is_idle) {
        uint64_t step = calc_delta_vruntime(EEVDF_GRANULARITY_NS, rq->curr->weight);
        rq->curr->vruntime_ns += step;
        eevdf_update_deadline(rq, rq->curr);
    }
    rq_unlock(rq);

    schedule();
}

void sched_block(enum task_state block_state)
{
    if (block_state != TASK_INTERRUPTIBLE && block_state != TASK_UNINTERRUPTIBLE) {
        block_state = TASK_INTERRUPTIBLE;
    }

    struct rq *rq = this_rq();
    rq_lock(rq);
    rq_account_curr_locked(rq, timer_now_ns());
    task_t *curr = rq->curr;
    if (curr && !curr->is_idle) {
        curr->state = block_state;
    }
    rq_unlock(rq);

    schedule();
}

void try_to_wake_up(task_t *t)
{
    if (!t || t->is_idle) {
        return;
    }

    uint32_t local_cpu = sched_cpu_id();
    struct rq *dst = select_wakeup_rq_locked(t, local_cpu);

    rq_lock(dst);
    if (t->state == TASK_INTERRUPTIBLE || t->state == TASK_UNINTERRUPTIBLE) {
        t->state = TASK_RUNNING;
        t->wakeup_ns = 0ULL;
        rq_enqueue_locked(dst, t, true);
    }
    rq_unlock(dst);
}

void task_mark_zombie(task_t *t)
{
    if (!t || t->is_idle) {
        return;
    }

    struct rq *rq = this_rq();
    rq_lock(rq);
    task_t *curr = rq->curr;
    t->state = TASK_ZOMBIE;
    rq_unlock(rq);

    reap_push_locked(t, curr);
}

static void wake_expired_sleepers(uint64_t now_ns, uint32_t local_cpu)
{
    aux_lock();
    task_t *expired = NULL;
    task_t **pp = &g_sleep_head;
    while (*pp) {
        task_t *t = *pp;
        if (now_ns >= t->wakeup_ns) {
            *pp = t->sleep_next;
            t->sleep_next = expired;
            expired = t;
        } else {
            pp = &t->sleep_next;
        }
    }
    aux_unlock();

    while (expired) {
        task_t *t = expired;
        expired = expired->sleep_next;
        t->sleep_next = NULL;
        t->wakeup_ns = 0ULL;

        if (!t->is_idle &&
            (t->state == TASK_INTERRUPTIBLE || t->state == TASK_UNINTERRUPTIBLE)) {
            struct rq *dst = select_wakeup_rq_locked(t, local_cpu);
            rq_lock(dst);
            t->state = TASK_RUNNING;
            rq_enqueue_locked(dst, t, true);
            rq_unlock(dst);
        }
    }
}

void sched_tick(void)
{
    bool need_resched = false;
    uint32_t cpu_id = sched_cpu_id();
    struct rq *rq = rq_for_cpu(cpu_id);
    uint64_t now_ns = timer_now_ns();

    wake_expired_sleepers(now_ns, cpu_id);

    rq_lock(rq);
    rq_account_curr_locked(rq, now_ns);

    task_t *curr = rq->curr;
    if (!curr || curr->is_idle) {
        need_resched = (rq->head != NULL);
    } else if (curr->slice_ns == 0ULL || curr->slice_left == 0U) {
        need_resched = true;
    } else if (rq->head) {
        /* Preempt if an eligible task has an earlier deadline or lags behind */
        for (task_t *it = rq->head; it; it = it->rq_next) {
            if (it->vruntime_ns <= rq->avg_vruntime_ns &&
                it->vdeadline_ns + EEVDF_GRANULARITY_NS <= curr->vdeadline_ns) {
                need_resched = true;
                break;
            }
        }
    }
    rq_unlock(rq);

    if (need_resched) {
        schedule();
    }
}

uint64_t sched_now_ns(void)
{
    return timer_now_ns();
}

static void sleep_insert(task_t *t, uint64_t wakeup_ns)
{
    if (!t || t->is_idle) {
        return;
    }

    t->wakeup_ns = wakeup_ns;

    aux_lock();
    for (task_t *it = g_sleep_head; it; it = it->sleep_next) {
        if (it == t) {
            aux_unlock();
            return;
        }
    }
    t->sleep_next = g_sleep_head;
    g_sleep_head = t;
    aux_unlock();
}

void schedule_timeout_ns(uint64_t ns)
{
    if (ns == 0ULL) {
        sched_yield();
        return;
    }

    struct rq *rq = this_rq();
    rq_lock(rq);
    task_t *self = rq->curr;
    if (!self || self->is_idle) {
        rq_unlock(rq);
        return;
    }

    uint64_t now = timer_now_ns();
    rq_account_curr_locked(rq, now);
    uint64_t deadline = (ns > UINT64_MAX - now) ? UINT64_MAX : (now + ns);
    self->state = TASK_INTERRUPTIBLE;
    rq_unlock(rq);

    sleep_insert(self, deadline);
    schedule();
}

void sch_sleep(uint64_t ns)
{
    schedule_timeout_ns(ns);
}

void sched_loop(void)
{
    for (;;) {
        uint32_t cpu_id = sched_cpu_id();
        struct rq *rq = rq_for_cpu(cpu_id);
        uint64_t now_ns = timer_now_ns();

        wake_expired_sleepers(now_ns, cpu_id);

        rq_lock(rq);
        rq_account_curr_locked(rq, now_ns);
        task_t *curr = rq->curr;
        bool has_work = (rq->head != NULL);
        rq_unlock(rq);

        reap_drain(curr);

        if (has_work) {
            schedule();
        } else {
            __asm__ volatile("hlt");
        }
    }
}