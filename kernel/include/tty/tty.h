#pragma once

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <common.h>

#define TTY_DEFAULT_MAX 512
#define TTY_CURRENT     ((size_t)-1)
#define TTY_AUTO        ((size_t)-2)

struct tty;

struct tty_ops {
    size_t (*write)(struct tty *tty, const char *buf, size_t len);
    int    (*read_char)(struct tty *tty); /* optional: -1 if none */
    void   (*on_switch)(struct tty *tty, bool active);
};

struct tty {
    size_t id;
    const char *name;
    const struct tty_ops *ops;
    void *priv;
    bool crnl;
};

#define MAX_TTY_DEF 512

void tty_set_max_tty(size_t max);
size_t tty_get_max_tty(void);

int tty_init(void);
int tty_register(size_t id, const char *name, const struct tty_ops *ops, void *priv);
int register_tty_by_name(const char *name, const struct tty_ops *ops, void *priv);

int tty_switch(size_t id);
int tty_switch_by_name(const char *name);
size_t tty_active_id(void);
void tty_clear(void);

size_t tty_write_raw(size_t id, const char *buf, size_t len);
size_t tty_vwrite(size_t id, const char *fmt, va_list args);
size_t tty_write(size_t id, const char *fmt, ...);

int tty_read_char(size_t id); /* returns char 0..255, or -1 if none available */
int tty_getchar(size_t id);   /* waits for a character via read_char + sched_yield */