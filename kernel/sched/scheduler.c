#include <sched/sched.h>
#include <time.h>
#include <mm/heap.h>

extern void kthread_context_switch(uint64_t *prev_rsp, uint64_t next_rsp);

static struct sched_entity *g_current = NULL;
static struct sched_entity *g_idle = NULL;
static struct sched_entity *g_rq_head = NULL;
static struct sched_entity *g_rq_tail = NULL;
static struct sched_entity *g_reap_list = NULL;
static struct sched_entity *g_sleep_head = NULL;

static void sched_push_reap(struct sched_entity *se)
{
    if (!se || se->is_idle || se == g_current) {
        return;
    }

    struct sched_entity *it = g_reap_list;
    while (it) {
        if (it == se) {
            return;
        }
        it = it->rq_next;
    }

    se->rq_next = g_reap_list;
    g_reap_list = se;
}

static void sched_drain_reap_list(void)
{
    struct sched_entity *cur = g_reap_list;
    g_reap_list = NULL;

    while (cur) {
        struct sched_entity *next = cur->rq_next;
        cur->rq_next = NULL;

        if (cur != g_current && cur->state == SCHED_ZOMBIE) {
            if (cur->ops && cur->ops->reap) {
                cur->ops->reap(cur);
            } else if (cur->stack_base) {
                kfree(cur->stack_base);
                cur->stack_base = NULL;
            }
            cur->stack_size = 0;
            cur->state = SCHED_UNUSED;
        } else if (cur->state == SCHED_ZOMBIE) {
            cur->rq_next = g_reap_list;
            g_reap_list = cur;
        }

        cur = next;
    }
}

void sched_enqueue(struct sched_entity *se)
{
    if (!se || se->is_idle || se->state != SCHED_RUNNABLE) {
        return;
    }

    struct sched_entity *it = g_rq_head;
    while (it) {
        if (it == se) {
            return;
        }
        it = it->rq_next;
    }

    se->rq_next = NULL;
    if (!g_rq_tail) {
        g_rq_head = se;
        g_rq_tail = se;
    } else {
        g_rq_tail->rq_next = se;
        g_rq_tail = se;
    }
}

static struct sched_entity *sched_dequeue_next(void)
{
    if (!g_rq_head) {
        return NULL;
    }

    struct sched_entity *se = g_rq_head;
    g_rq_head = se->rq_next;
    if (!g_rq_head) {
        g_rq_tail = NULL;
    }
    se->rq_next = NULL;
    return se;
}

static void sched_entry_trampoline(void)
{
    struct sched_entity *self = g_current;
    if (self && self->entry) {
        self->entry(self->arg);
    }
    if (self && self->ops && self->ops->on_exit) {
        self->ops->on_exit(self);
    }
    sched_mark_zombie(self);
    sched_yield();
    for (;;) {
        __asm__ __volatile__("hlt");
    }
}

void sched_entity_init(struct sched_entity *se,
                       sched_id_t id,
                       uint8_t *stack_base,
                       size_t stack_size,
                       void (*entry)(void *),
                       void *arg,
                       bool is_idle,
                       void *owner,
                       const struct sched_ops *ops)
{
    if (!se) {
        return;
    }

    se->id = id;
    se->state = is_idle ? SCHED_RUNNABLE : SCHED_UNUSED;
    se->is_idle = is_idle;
    se->time_slice = 4U;
    se->slice_left = 4U;
    se->stack_base = stack_base;
    se->stack_size = stack_size;
    se->entry = entry;
    se->arg = arg;
    se->owner = owner;
    se->ops = ops;
    se->rq_next = NULL;
    se->wakeup_ns = 0;
    se->sleep_next = NULL;

    if (stack_base && stack_size >= sizeof(struct sched_ctx) + 16U) {
        uintptr_t sp = ((uintptr_t)stack_base + stack_size) & ~15ULL;
        sp -= sizeof(struct sched_ctx);
        struct sched_ctx *ctx = (struct sched_ctx *)sp;
        ctx->r15 = 0;
        ctx->r14 = 0;
        ctx->r13 = (uint64_t)(uintptr_t)entry;
        ctx->r12 = (uint64_t)(uintptr_t)arg;
        ctx->rbx = 0;
        ctx->rbp = 0;
        ctx->rip = (uint64_t)(uintptr_t)sched_entry_trampoline;
        se->rsp = (uint64_t)sp;
    } else {
        se->rsp = 0;
    }
}

static void sched_switch_to(enum sched_state prev_new_state)
{
    sched_drain_reap_list();

    struct sched_entity *prev = g_current;
    if (prev) {
        if (prev_new_state == SCHED_ZOMBIE) {
            prev->state = SCHED_ZOMBIE;
            sched_push_reap(prev);
        } else if (prev_new_state == SCHED_BLOCKED) {
            prev->state = SCHED_BLOCKED;
        } else if (!prev->is_idle && prev->state == SCHED_RUNNING) {
            prev->state = SCHED_RUNNABLE;
            sched_enqueue(prev);
        } else if (prev->is_idle) {
            prev->state = SCHED_RUNNABLE;
        }
    }

    struct sched_entity *next = sched_dequeue_next();
    if (!next) {
        next = g_idle;
    }

    next->slice_left = next->time_slice;
    next->state = SCHED_RUNNING;
    g_current = next;

    if (prev && !prev->is_idle && prev->state == SCHED_ZOMBIE) {
        sched_push_reap(prev);
    }

    if (prev && next != prev) {
        kthread_context_switch(&prev->rsp, next->rsp);
    }
}

void sched_init(void)
{
    static uint8_t idle_stack[8192] __attribute__((aligned(16)));
    static struct sched_entity idle_se;

    sched_entity_init(&idle_se, 0, idle_stack, sizeof(idle_stack),
                      NULL, NULL, true, NULL, NULL);
    idle_se.state = SCHED_RUNNING;
    g_idle = &idle_se;
    g_current = &idle_se;
}

void sched_yield(void)
{
    sched_switch_to(SCHED_RUNNABLE);
}

void sched_block(enum sched_state block_state)
{
    if (block_state != SCHED_BLOCKED) {
        block_state = SCHED_BLOCKED;
    }
    sched_switch_to(block_state);
}

void sched_wake(struct sched_entity *se)
{
    if (!se || se->is_idle) {
        return;
    }
    if (se->state == SCHED_BLOCKED) {
        se->state = SCHED_RUNNABLE;
        sched_enqueue(se);
    }
}

void sched_mark_zombie(struct sched_entity *se)
{
    if (!se || se->is_idle) {
        return;
    }
    se->state = SCHED_ZOMBIE;
    sched_push_reap(se);
}

static void sched_wake_expired_sleepers(uint64_t now_ns)
{
    struct sched_entity **pp = &g_sleep_head;
    while (*pp) {
        struct sched_entity *se = *pp;
        if (now_ns >= se->wakeup_ns) {
            *pp = se->sleep_next;
            se->sleep_next = NULL;
            se->wakeup_ns = 0;
            sched_wake(se);
        } else {
            pp = &se->sleep_next;
        }
    }
}

void sched_tick(void)
{
    sched_wake_expired_sleepers(sched_now_ns());

    if (!g_current || g_current->is_idle) {
        if (g_rq_head) {
            sched_switch_to(SCHED_RUNNABLE);
        }
        return;
    }

    if (g_current->slice_left > 1U) {
        g_current->slice_left--;
        return;
    }

    sched_switch_to(SCHED_RUNNABLE);
}

struct sched_entity *sched_current(void)
{
    return g_current;
}

uint64_t sched_now_ns(void)
{
    return timer_now_ns();
}

static void sched_sleep_insert(struct sched_entity *se, uint64_t wakeup_ns)
{
    if (!se || se->is_idle) {
        return;
    }

    se->wakeup_ns = wakeup_ns;

    /* Avoid duplicate insertion if already in sleep list */
    struct sched_entity **cur = &g_sleep_head;
    while (*cur) {
        if (*cur == se) {
            return;
        }
        cur = &(*cur)->sleep_next;
    }

    se->sleep_next = g_sleep_head;
    g_sleep_head = se;
}

void sch_sleep(uint64_t ns)
{
    if (ns == 0) {
        sched_yield();
        return;
    }

    struct sched_entity *self = g_current;
    if (!self || self->is_idle) {
        return;
    }

    uint64_t now = sched_now_ns();
    uint64_t deadline = (ns > UINT64_MAX - now) ? UINT64_MAX : (now + ns);

    sched_sleep_insert(self, deadline);
    sched_block(SCHED_BLOCKED);
}

void sched_loop(void)
{
    for (;;) {
        sched_wake_expired_sleepers(sched_now_ns());
        sched_drain_reap_list();
        if (g_rq_head) {
            sched_switch_to(SCHED_RUNNABLE);
        } else {
            __asm__ __volatile__("hlt");
        }
    }
}