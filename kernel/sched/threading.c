#include <sched/kthread.h>
#include <mm/heap.h>
#include <common.h>

static struct kthread *g_kthreads = NULL;
static ktid_t g_next_tid = 1;

static struct kthread *kthread_find(ktid_t tid)
{
    struct kthread *cur = g_kthreads;
    while (cur) {
        if (cur->tid == tid && cur->state != KTHREAD_UNUSED) {
            return cur;
        }
        cur = cur->next;
    }
    return NULL;
}

static void kthread_register(struct kthread *kt)
{
    kt->next = g_kthreads;
    g_kthreads = kt;
}

static void kthread_unregister(struct kthread *kt)
{
    struct kthread **pp = &g_kthreads;
    while (*pp) {
        if (*pp == kt) {
            *pp = kt->next;
            kt->next = NULL;
            return;
        }
        pp = &(*pp)->next;
    }
}

static void kthread_entry_adapter(void *raw_kt)
{
    struct kthread *kt = (struct kthread *)raw_kt;
    if (!kt || !kt->start_routine) {
        kthread_exit(NULL);
    }
    void *ret = kt->start_routine(kt->arg);
    kthread_exit(ret);
}

static void kthread_on_exit(struct sched_entity *se)
{
    if (!se || !se->owner) {
        return;
    }
    struct kthread *kt = (struct kthread *)se->owner;
    struct sched_entity *waiter = kt->joiner;
    kt->joiner = NULL;

    if (kt->detached) {
        kt->state = KTHREAD_DETACHED_ZOMBIE;
    } else {
        kt->state = KTHREAD_JOINABLE_ZOMBIE;
    }

    if (waiter) {
        sched_wake(waiter);
    }
}

static void kthread_reap(struct sched_entity *se)
{
    if (!se || !se->owner) {
        return;
    }
    struct kthread *kt = (struct kthread *)se->owner;

    /* Only free detached zombies automatically; joinable ones stay until kthread_join */
    if (kt->state != KTHREAD_DETACHED_ZOMBIE && !kt->joined) {
        return;
    }

    kthread_unregister(kt);
    kt->state = KTHREAD_UNUSED;
    if (se->stack_base) {
        kfree(se->stack_base);
        se->stack_base = NULL;
    }
    kfree(kt);
}

static const struct sched_ops g_kthread_sched_ops = {
    .on_exit = kthread_on_exit,
    .reap    = kthread_reap
};

void kthread_subsys_init(void)
{
    g_kthreads = NULL;
    g_next_tid = 1;
}

int kthread_create(ktid_t *tid_out,
                   const struct kthread_attr *attr,
                   void *(*start_routine)(void *),
                   void *arg)
{
    if (!start_routine) {
        return -1;
    }

    size_t stack_sz = (attr && attr->stack_size >= 4096U)
                      ? attr->stack_size
                      : KTHREAD_DEFAULT_STACK_SIZE;

    struct kthread *kt = (struct kthread *)kmalloc(sizeof(struct kthread));
    if (!kt) {
        return -1;
    }

    uint8_t *stack = (uint8_t *)kmalloc(stack_sz);
    if (!stack) {
        kfree(kt);
        return -1;
    }

    kt->tid = g_next_tid++;
    kt->state = KTHREAD_RUNNABLE;
    kt->detached = attr ? attr->detached : false;
    kt->joined = false;
    kt->start_routine = start_routine;
    kt->arg = arg;
    kt->retval = NULL;
    kt->joiner = NULL;
    kt->next = NULL;

    const char *src_name = (attr && attr->name) ? attr->name : "kthread";
    strncpy(kt->name, src_name, KTHREAD_NAME_MAX - 1U);
    kt->name[KTHREAD_NAME_MAX - 1U] = '\0';

    sched_entity_init(&kt->se,
                      kt->tid,
                      stack,
                      stack_sz,
                      kthread_entry_adapter,
                      kt,
                      false,
                      kt,
                      &g_kthread_sched_ops);
    kt->se.state = SCHED_RUNNABLE;

    kthread_register(kt);
    sched_enqueue(&kt->se);

    if (tid_out) {
        *tid_out = kt->tid;
    }
    return 0;
}

void kthread_exit(void *retval)
{
    struct sched_entity *se = sched_current();
    struct kthread *kt = (se && se->owner) ? (struct kthread *)se->owner : NULL;

    if (kt) {
        kt->retval = retval;
        kt->state = kt->detached ? KTHREAD_DETACHED_ZOMBIE
                                 : KTHREAD_JOINABLE_ZOMBIE;
    }

    sched_mark_zombie(se);

    if (kt && kt->joiner) {
        struct sched_entity *waiter = kt->joiner;
        kt->joiner = NULL;
        sched_wake(waiter);
    }

    sched_yield();
    for (;;) {
        __asm__ __volatile__("hlt");
    }
}

int kthread_join(ktid_t tid, void **retval_out)
{
    struct kthread *target = kthread_find(tid);
    if (!target || target->detached) {
        return -1;
    }

    struct sched_entity *self_se = sched_current();
    struct kthread *self_kt = (self_se && self_se->owner)
                             ? (struct kthread *)self_se->owner
                             : NULL;

    for (;;) {
        if (target->state == KTHREAD_JOINABLE_ZOMBIE ||
            target->state == KTHREAD_UNUSED) {
            break;
        }

        target->joiner = self_se;
        if (self_kt) {
            self_kt->state = KTHREAD_BLOCKED;
        }

        if (target->state == KTHREAD_JOINABLE_ZOMBIE ||
            target->state == KTHREAD_UNUSED) {
            target->joiner = NULL;
            if (self_kt) {
                self_kt->state = KTHREAD_RUNNABLE;
            }
            break;
        }

        sched_block(SCHED_BLOCKED);

        if (self_kt) {
            self_kt->state = KTHREAD_RUNNABLE;
        }
    }

    if (retval_out) {
        *retval_out = target->retval;
    }

    target->joined = true;
    target->state = KTHREAD_DETACHED_ZOMBIE;
    sched_mark_zombie(&target->se);
    return 0;
}

int kthread_detach(ktid_t tid)
{
    struct kthread *target = kthread_find(tid);
    if (!target || target->joined) {
        return -1;
    }
    target->detached = true;
    if (target->state == KTHREAD_JOINABLE_ZOMBIE) {
        target->state = KTHREAD_DETACHED_ZOMBIE;
        sched_mark_zombie(&target->se);
    }
    return 0;
}

void kthread_yield(void)
{
    sched_yield();
}

struct kthread *kthread_self(void)
{
    struct sched_entity *se = sched_current();
    return (se && se->owner) ? (struct kthread *)se->owner : NULL;
}