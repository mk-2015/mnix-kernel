#pragma once

#include <common.h>
#include <stdarg.h>

#define SERIAL_PROBE(fn) \
    __attribute__((used, aligned(8), section(".serial_probes"))) \
    static void (*const fn##_ptr)(void) = fn;
struct serial_port;

struct serial_ops {
    bool (*can_read)(struct serial_port *port);
    char (*read_char)(struct serial_port *port);
    bool (*can_write)(struct serial_port *port);
    void (*write_char)(struct serial_port *port, char c);
};

struct serial_port {
    const char *name;
    const struct serial_ops *ops;
    void *priv;
    bool initialized;
};

#define SERIAL_MAX_DEVICES 16

/* Registration of all known serial drivers */
void serial_probe_all(void);
void serial_write_char_dev(struct serial_port *port, char c);
void serial_write_str_dev(struct serial_port *port, const char *s);
void serial_write_all(const char *s);
int serial_register(struct serial_port *port);
size_t serial_vprintf_dev(struct serial_port *port, const char *fmt, va_list args);
size_t serial_printf_dev(struct serial_port *port, const char *fmt, ...);
size_t serial_vprintf_all(const char *fmt, va_list args);
size_t serial_printf_all(const char *fmt, ...);
