#include <serial/serial.h>
#include <stdarg.h>
#include <tty/tty.h>
#include <util.h>

#define SERIAL_FORMAT_BUFFER_SIZE 512

static struct serial_port *ports[SERIAL_MAX_DEVICES];
static size_t port_count = 0;

static const char *const tty_names[SERIAL_MAX_DEVICES] = {
    "ttyS0", "ttyS1", "ttyS2", "ttyS3",
    "ttyS4", "ttyS5", "ttyS6", "ttyS7",
    "ttyS8", "ttyS9", "ttyS10", "ttyS11",
    "ttyS12", "ttyS13", "ttyS14", "ttyS15",
};

static size_t serial_tty_write(struct tty *tty, const char *buf, size_t len)
{
    if (!tty || !tty->priv || !buf || len == 0) {
        return 0;
    }

    struct serial_port *port = tty->priv;
    if (!port->initialized || !port->ops || !port->ops->write_char) {
        return 0;
    }

    for (size_t i = 0; i < len; i++) {
        serial_write_char_dev(port, buf[i]);
    }
    return len;
}

static int serial_tty_read_char(struct tty *tty)
{
    if (!tty || !tty->priv) {
        return -1;
    }

    struct serial_port *port = tty->priv;
    if (!port->initialized || !port->ops || !port->ops->read_char) {
        return -1;
    }
    if (port->ops->can_read && !port->ops->can_read(port)) {
        return -1;
    }

    return (unsigned char)port->ops->read_char(port);
}

static const struct tty_ops serial_tty_ops = {
    .write = serial_tty_write,
    .read_char = serial_tty_read_char,
    .on_switch = NULL,
};

int serial_register(struct serial_port *port)
{
  if (!port || !port->initialized || !port->ops || !port->ops->write_char ||
      port_count >= SERIAL_MAX_DEVICES) {
    return -1;
  }

  for (size_t i = 0; i < port_count; i++) {
    if (ports[i] == port) {
      return -1;
    }
  }

  if (register_tty_by_name(tty_names[port_count], &serial_tty_ops, port) != 0) {
    return -1;
  }

  ports[port_count++] = port;
  return 0;
}

void serial_write_char_dev(struct serial_port *port, char c)
{
    if (!port || !port->initialized || !port->ops || !port->ops->write_char) {
        return;
    }
    if (c == '\n') {
        port->ops->write_char(port, '\r');
    }
    port->ops->write_char(port, c);
}

void serial_write_str_dev(struct serial_port *port, const char *s)
{
    if (!s) {
        return;
    }
    while (*s) {
        serial_write_char_dev(port, *s++);
    }
}

void serial_write_all(const char *s)
{
    if (!s) {
        return;
    }
    for (size_t i = 0; i < port_count; i++) {
        if (ports[i]) {
            serial_write_str_dev(ports[i], s);
        }
    }
}

static size_t serial_vprintf_to_port(struct serial_port *port,
                                     const char *fmt, va_list args)
{
    if (!port || !port->initialized || !fmt) {
        return 0;
    }

    char buffer[SERIAL_FORMAT_BUFFER_SIZE];
    va_list copy;
    va_copy(copy, args);
    int formatted = k_vsnprintf(buffer, sizeof(buffer), fmt, copy);
    va_end(copy);

    if (formatted <= 0) {
        return 0;
    }

    size_t len = (size_t)formatted;
    if (len >= sizeof(buffer)) {
        len = sizeof(buffer) - 1;
    }
    serial_write_str_dev(port, buffer);
    return len;
}

size_t serial_vprintf_dev(struct serial_port *port, const char *fmt, va_list args)
{
    return serial_vprintf_to_port(port, fmt, args);
}

size_t serial_printf_dev(struct serial_port *port, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    size_t written = serial_vprintf_to_port(port, fmt, args);
    va_end(args);
    return written;
}

size_t serial_vprintf_all(const char *fmt, va_list args)
{
    if (!fmt) {
        return 0;
    }

    char buffer[SERIAL_FORMAT_BUFFER_SIZE];
    va_list copy;
    va_copy(copy, args);
    int formatted = k_vsnprintf(buffer, sizeof(buffer), fmt, copy);
    va_end(copy);

    if (formatted <= 0) {
        return 0;
    }

    size_t len = (size_t)formatted;
    if (len >= sizeof(buffer)) {
        len = sizeof(buffer) - 1;
    }

    bool wrote = false;
    for (size_t i = 0; i < port_count; i++) {
        if (ports[i] && ports[i]->initialized) {
            serial_write_str_dev(ports[i], buffer);
            wrote = true;
        }
    }
    return wrote ? len : 0;
}

size_t serial_printf_all(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    size_t written = serial_vprintf_all(fmt, args);
    va_end(args);
    return written;
}