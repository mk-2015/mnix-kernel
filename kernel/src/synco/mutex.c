#include <sync/mutex.h>
#include <sched/sched.h>

static void waiter_push(mutex_t *m, struct mutex_waiter *w)
{
    w->next = NULL;
    w->woken = false;
    if (!m->wait_tail) {
        m->wait_head = w;
        m->wait_tail = w;
    } else {
        m->wait_tail->next = w;
        m->wait_tail = w;
    }
}

static struct mutex_waiter *waiter_pop(mutex_t *m)
{
    struct mutex_waiter *w = m->wait_head;
    if (!w) {
        return NULL;
    }
    m->wait_head = w->next;
    if (!m->wait_head) {
        m->wait_tail = NULL;
    }
    w->next = NULL;
    return w;
}

static bool waiter_remove(mutex_t *m, struct mutex_waiter *target)
{
    struct mutex_waiter *prev = NULL;
    struct mutex_waiter *cur = m->wait_head;
    while (cur) {
        if (cur == target) {
            if (prev) {
                prev->next = cur->next;
            } else {
                m->wait_head = cur->next;
            }
            if (m->wait_tail == cur) {
                m->wait_tail = prev;
            }
            cur->next = NULL;
            return true;
        }
        prev = cur;
        cur = cur->next;
    }
    return false;
}

void mutex_init(mutex_t *m)
{
    if (!m) {
        return;
    }
    spinlock_init(&m->guard);
    m->locked = false;
    m->owner = NULL;
    m->wait_head = NULL;
    m->wait_tail = NULL;
}

bool mutex_trylock(mutex_t *m)
{
    if (!m) {
        return false;
    }

    struct task *self = sched_current_task();
    spin_lock(&m->guard);
    if (!m->locked) {
        m->locked = true;
        m->owner = self;
        spin_unlock(&m->guard);
        return true;
    }
    spin_unlock(&m->guard);
    return false;
}

void mutex_lock(mutex_t *m)
{
    if (!m) {
        return;
    }

    struct task *self = sched_current_task();

    for (;;) {
        spin_lock(&m->guard);
        if (!m->locked) {
            m->locked = true;
            m->owner = self;
            spin_unlock(&m->guard);
            return;
        }

        if (!self) {
            /* Early boot before scheduler/current task is active: spin briefly */
            spin_unlock(&m->guard);
            sched_yield();
            continue;
        }

        struct mutex_waiter w = {
            .task = self,
            .next = NULL,
            .woken = false,
        };
        waiter_push(m, &w);

        /* Mark blocked BEFORE dropping m->guard so a concurrent unlock/wakeup
         * cannot race between our check and sched_block(). */
        self->state = TASK_UNINTERRUPTIBLE;
        spin_unlock(&m->guard);

        while (!w.woken) {
            sched_block(TASK_UNINTERRUPTIBLE);
        }

        /* Clean up if woken spuriously before ownership was handed to us */
        spin_lock(&m->guard);
        if (w.woken) {
            /* Ownership was explicitly handed off to us by mutex_unlock(). */
            m->owner = self;
            spin_unlock(&m->guard);
            return;
        }
        waiter_remove(m, &w);
        spin_unlock(&m->guard);
    }
}

void mutex_unlock(mutex_t *m)
{
    if (!m) {
        return;
    }

    spin_lock(&m->guard);
    struct mutex_waiter *next_w = waiter_pop(m);
    struct task *wake_target = NULL;

    if (next_w) {
        /* Transfer lock ownership directly to the woken waiter so another core
         * cannot steal it while the waiter is about to run. */
        m->locked = true;
        m->owner = next_w->task;
        next_w->woken = true;
        wake_target = next_w->task;
    } else {
        m->locked = false;
        m->owner = NULL;
    }

    spin_unlock(&m->guard);

    if (wake_target) {
        try_to_wake_up(wake_target);
    }
}