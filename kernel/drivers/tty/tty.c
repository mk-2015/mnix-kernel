#include <printk.h>
#include <tty/tty.h>
#include <util.h>
#include <dmg/dmg.h>
#include <sched/sched.h>

#define TTY_HARD_LIMIT 1024     

#ifndef __DEBUG__
static
#endif
struct tty *tty_table[TTY_HARD_LIMIT];
#ifndef __DEBUG__
static
#endif
size_t tty_max = TTY_DEFAULT_MAX;
#ifndef __DEBUG__
static
#endif
size_t tty_active = 0;
#ifndef __DEBUG__
static
#endif
bool tty_initialized = false;

static struct tty *tty_resolve(size_t id)
{
    size_t target = (id == TTY_CURRENT) ? tty_active : id;
    if (target >= tty_max) {
        return NULL;
    }
    return tty_table[target];
}

void tty_set_max_tty(size_t max)
{
    if (max == 0) {
        return;
    }
    if (max > TTY_HARD_LIMIT) {
        max = TTY_HARD_LIMIT;
    }
    tty_max = max;
    if (tty_active >= tty_max) {
        tty_active = 0;
    }
}

size_t tty_get_max_tty(void)
{
    return tty_max;
}

int tty_init(void)
{
    for (size_t i = 0; i < TTY_HARD_LIMIT; i++) {
        tty_table[i] = NULL;
    }
    tty_set_max_tty(MAX_TTY_DEF);
    tty_active = 0;
    tty_initialized = true;
    return 0;
}

int tty_switch_by_name(const char *name)
{
    if (!tty_initialized || !name) {
        return -1;
    }

    for (size_t i = 0; i < tty_max; i++) {
        if (tty_table[i] && tty_table[i]->name &&
            k_strcmp(tty_table[i]->name, name) == 0) {
            return tty_switch(i);
        }
    }

    return -1;
}

int tty_register(size_t id, const char *name, const struct tty_ops *ops, void *priv)
{
    if (!tty_initialized || !ops || !ops->write) {
        return -1;
    }

    if (id == TTY_AUTO) {
        for (size_t i = 0; i < tty_max; i++) {
            if (!tty_table[i]) {
                id = i;
                break;
            }
        }
    }

    if (id >= tty_max || tty_table[id] != NULL) {
        return -1;
    }

    static struct tty static_ttys[TTY_HARD_LIMIT];
    struct tty *t = &static_ttys[id];
    t->id = id;
    t->name = name;
    t->ops = ops;
    t->priv = priv;
    t->crnl = true;

    tty_table[id] = t;
    return 0;
}

int tty_read_char(size_t id)
{
    if (!tty_initialized) {
        return -1;
    }

    struct tty *t = tty_resolve(id);
    if (t && t->ops && t->ops->read_char) {
        int ch = t->ops->read_char(t);
        if (ch >= 0) {
            return ch;
        }
    }

    /* If targeting TTY_CURRENT and the active TTY has no read_char (or nothing ready),
     * check other registered TTYs that provide read_char (e.g., ttyS0 or tty0). */
    if (id == TTY_CURRENT) {
        for (size_t i = 0; i < tty_max; i++) {
            struct tty *cand = tty_table[i];
            if (cand && cand != t && cand->ops && cand->ops->read_char) {
                int ch = cand->ops->read_char(cand);
                if (ch >= 0) {
                    return ch;
                }
            }
        }
    }

    return -1;
}

int tty_getchar(size_t id)
{
    for (;;) {
        int ch = tty_read_char(id);
        if (ch >= 0) {
            return ch;
        }
        sched_yield();
    }
}

int register_tty_by_name(const char *name, const struct tty_ops *ops, void *priv)
{
    if (!tty_initialized || !name || !ops || !ops->write) {
        return -1;
    }

    /* If already registered under this name, don't duplicate */
    for (size_t i = 0; i < tty_max; i++) {
        if (tty_table[i] && tty_table[i]->name &&
            k_strcmp(tty_table[i]->name, name) == 0) {
            return -1;
        }
    }

    /* Find first free slot */
    for (size_t i = 0; i < tty_max; i++) {
        if (tty_table[i] == NULL) {
            return tty_register(i, name, ops, priv);
        }
    }

    return -1;
}

int tty_switch(size_t id)
{
    if (!tty_initialized || id >= tty_max || !tty_table[id]) {
        return -1;
    }
    if (id == tty_active) {
        return 0;
    }

    struct tty *prev = tty_table[tty_active];
    struct tty *next = tty_table[id];

    if (prev && prev->ops && prev->ops->on_switch) {
        prev->ops->on_switch(prev, false);
    }

    tty_active = id;

    if (next->ops && next->ops->on_switch) {
        next->ops->on_switch(next, true);
    }

    return 0;
}

size_t tty_active_id(void)
{
    return tty_active;
}

void tty_clear(void)
{
    tty_write(TTY_CURRENT, "\033[2J\033[H");
}

size_t tty_write_raw(size_t id, const char *buf, size_t len)
{
    struct tty *t = tty_resolve(id);
    if (!t || !t->ops || !t->ops->write || !buf || len == 0) {
        return 0;
    }

    if (!t->crnl) {
        return t->ops->write(t, buf, len);
    }

    size_t written = 0;
    for (size_t i = 0; i < len; i++) {
        if (buf[i] == '\n') {
            static const char crlf[2] = { '\r', '\n' };
            written += t->ops->write(t, crlf, 2);
        } else {
            written += t->ops->write(t, &buf[i], 1);
        }
    }
    return written;
}

size_t tty_vwrite(size_t id, const char *fmt, va_list args)
{
    struct tty *t = tty_resolve(id);
    if (!t || !fmt) {
        return 0;
    }

    char buf[256];
    va_list copy;
    va_copy(copy, args);
    int n = k_vsnprintf(buf, sizeof(buf), fmt, copy);
    va_end(copy);

    if (n <= 0) {
        return 0;
    }

    size_t len = (size_t)n;
    if (len >= sizeof(buf)) {
        len = sizeof(buf) - 1;
    }

    return tty_write_raw(id, buf, len);
}

size_t tty_write(size_t id, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    size_t out = tty_vwrite(id, fmt, args);
    va_end(args);
    return out;
}

static int tty_subsystem_probe(void)
{
    if (!tty_initialized) {
        return -1;
    }

    if (tty_switch_by_name("tty0") == 0 || tty_switch_by_name("ttyS0") == 0) {
        return 0;
    }

    return 0;
}

DMG_DEFINE_SUBSYSTEM(tty_subsys, "tty", DMG_PRIO_TTY, true, tty_init, tty_subsystem_probe);