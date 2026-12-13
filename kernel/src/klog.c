#include <printk.h>
#include <serial/serial.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <tty/tty.h>

static bool klog_tty_attached = false;
static size_t klog_tty_target = TTY_CURRENT;

#define KLOG_FIXED_CAP 2048
#define KLOG_HEAP_CAP  16384
#define KLOG_LINE_CAP  512

/* Provide weak/fallback heap hooks until your kheap header defines kmalloc/kfree */
__attribute__((weak)) void *kmalloc(size_t size)
{
    (void)size;
    return NULL;
}

__attribute__((weak)) void kfree(void *ptr)
{
    (void)ptr;
}

struct log_ring {
    char *buf;
    size_t cap;
    size_t head;      /* Next write position */
    size_t count;     /* Bytes currently stored */
    bool owns_buf;
};

static char fixed_storage[KLOG_FIXED_CAP];
static struct log_ring fixed_ring = {
    .buf = fixed_storage,
    .cap = KLOG_FIXED_CAP,
    .head = 0,
    .count = 0,
    .owns_buf = false,
};

static struct log_ring heap_ring = {
    .buf = NULL,
    .cap = 0,
    .head = 0,
    .count = 0,
    .owns_buf = false,
};

static struct log_ring *active_ring = &fixed_ring;
static int current_mode = KLOG_FIXED_BUFFER;
static int min_loglevel = DEBUG;

void klog_attach_tty(size_t id)
{
    klog_tty_target = id;
    klog_tty_attached = true;
}

void klog_detach_tty(void)
{
    klog_tty_attached = false;
}

static void ring_push_byte(struct log_ring *r, char c)
{
    if (!r || !r->buf || r->cap == 0) {
        return;
    }

    if (r->count == r->cap) {
        /* Overwrite oldest byte when full */
        r->buf[r->head] = c;
        r->head = (r->head + 1) % r->cap;
    } else {
        size_t tail = (r->head + r->count) % r->cap;
        r->buf[tail] = c;
        r->count++;
    }
}

static void ring_push_str(struct log_ring *r, const char *s)
{
    if (!s) {
        s = "(null)";
    }
    while (*s) {
        ring_push_byte(r, *s++);
    }
}

static void ring_replay_to_ring(struct log_ring *src, struct log_ring *dst)
{
    if (!src || !dst || !src->buf || !dst->buf || src->count == 0) {
        return;
    }

    size_t start = (src->count < src->cap) ? 0 : src->head;
    for (size_t i = 0; i < src->count; i++) {
        size_t idx = (start + i) % src->cap;
        ring_push_byte(dst, src->buf[idx]);
    }
}

static const char *level_prefix(int level)
{
    switch (level) {
    case DEBUG:    return "debug: ";
    case INFO:     return "info:  ";
    case WARNING:  return "warn:  ";
    case ERROR:    return "error:   ";
    case CRITICAL: return "critical:  ";
    case PANIC:    return "panic: ";
    default:       return "generic:   ";
    }
}

struct line_builder {
    char buf[KLOG_LINE_CAP];
    size_t len;
};

static void lb_putc(struct line_builder *lb, char c)
{
    if (c == '\n') {
        lb_putc(lb, '\r');
    }

    if (lb->len + 1 < KLOG_LINE_CAP) {
        lb->buf[lb->len++] = c;
    } else {
        lb->buf[lb->len] = '\0';
        if (klog_tty_attached) {
            tty_write(klog_tty_target, lb->buf, lb->len);
        }
        serial_write_all(lb->buf);
        ring_push_str(active_ring, lb->buf);
        lb->len = 0;
        lb->buf[lb->len++] = c;
    }
}

static void lb_str_fmt(struct line_builder *lb, const char *s,
                       int width, int precision, bool left_align)
{
    if (!s) {
        s = "(null)";
    }

    size_t max_len = (precision >= 0) ? (size_t)precision : (size_t)-1;
    size_t slen = 0;
    while (slen < max_len && s[slen] != '\0') {
        slen++;
    }

    int pad = (width > (int)slen) ? (width - (int)slen) : 0;

    if (!left_align) {
        while (pad-- > 0) {
            lb_putc(lb, ' ');
        }
    }

    for (size_t i = 0; i < slen; i++) {
        lb_putc(lb, s[i]);
    }

    if (left_align) {
        while (pad-- > 0) {
            lb_putc(lb, ' ');
        }
    }
}

static void lb_uint_fmt(struct line_builder *lb, unsigned long long val,
                       unsigned base, bool uppercase,
                       int width, int precision, char pad_char, bool left_align)
{
    char tmp[32];
    size_t digits_len = 0;
    const char *digits = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";

    if (precision == 0 && val == 0) {
        digits_len = 0;
    } else if (val == 0) {
        tmp[digits_len++] = '0';
    } else {
        while (val > 0 && digits_len < sizeof(tmp)) {
            tmp[digits_len++] = digits[val % base];
            val /= base;
        }
    }

    int prec_zeros = (precision > (int)digits_len) ? (precision - (int)digits_len) : 0;
    int total_len = (int)digits_len + prec_zeros;
    int pad = (width > total_len) ? (width - total_len) : 0;

    char effective_pad = (precision >= 0 || left_align) ? ' ' : pad_char;

    if (!left_align) {
        while (pad-- > 0) {
            lb_putc(lb, effective_pad);
        }
    }
    while (prec_zeros-- > 0) {
        lb_putc(lb, '0');
    }
    while (digits_len > 0) {
        lb_putc(lb, tmp[--digits_len]);
    }
    if (left_align) {
        while (pad-- > 0) {
            lb_putc(lb, ' ');
        }
    }
}

static void lb_puts(struct line_builder *lb, const char *s)
{
    if (!s) {
        s = "(null)";
    }
    while (*s) {
        lb_putc(lb, *s++);
    }
}

static void lb_flush(struct line_builder *lb)
{
    if (lb->len > 0) {
        lb->buf[lb->len] = '\0';
        if (klog_tty_attached) {
            tty_write(klog_tty_target, lb->buf, lb->len);
        }
        
        serial_write_all(lb->buf);
        ring_push_str(active_ring, lb->buf);
        lb->len = 0;
    }
}

static void lb_uint(struct line_builder *lb, unsigned long long val,
                    unsigned base, bool uppercase, int min_width, char pad_char)
{
    char tmp[32];
    size_t idx = 0;
    const char *digits = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";

    if (val == 0) {
        tmp[idx++] = '0';
    } else {
        while (val > 0 && idx < sizeof(tmp)) {
            tmp[idx++] = digits[val % base];
            val /= base;
        }
    }

    int len = (int)idx;
    int pad = (min_width > len) ? (min_width - len) : 0;

    while (pad-- > 0) {
        lb_putc(lb, pad_char);
    }
    while (idx > 0) {
        lb_putc(lb, tmp[--idx]);
    }
}

static void lb_int(struct line_builder *lb, long long val,
                   int min_width, char pad_char)
{
    unsigned long long mag;
    bool neg = false;

    if (val < 0) {
        neg = true;
        mag = (unsigned long long)(-(val + 1)) + 1ULL;
    } else {
        mag = (unsigned long long)val;
    }

    if (neg && pad_char == '0') {
        lb_putc(lb, '-');
        lb_uint(lb, mag, 10, false, (min_width > 0) ? min_width - 1 : 0, '0');
        return;
    }

    if (neg) {
        int len = 1;
        unsigned long long t = mag;
        while (t >= 10) {
            t /= 10;
            len++;
        }
        int pad = (min_width > len) ? (min_width - len) : 0;
        while (pad-- > 0) {
            lb_putc(lb, pad_char);
        }
        lb_putc(lb, '-');
        lb_uint(lb, mag, 10, false, 0, ' ');
    } else {
        lb_uint(lb, mag, 10, false, min_width, pad_char);
    }
}

void klog_set_level(int level)
{
    min_loglevel = level;
}

void init_klog(int kloglevel)
{
    if (kloglevel == KLOG_FIXED_BUFFER) {
        fixed_ring.head = 0;
        fixed_ring.count = 0;
        active_ring = &fixed_ring;
        current_mode = KLOG_FIXED_BUFFER;
        return;
    }

    if (kloglevel == KLOG_HEAP_BUFFER) {
        if (!heap_ring.buf) {
            char *mem = (char *)kmalloc(KLOG_HEAP_CAP);
            if (!mem) {
                /* Heap not ready or allocation failed: stay on fixed buffer */
                return;
            }
            heap_ring.buf = mem;
            heap_ring.cap = KLOG_HEAP_CAP;
            heap_ring.head = 0;
            heap_ring.count = 0;
            heap_ring.owns_buf = true;

            if (current_mode == KLOG_FIXED_BUFFER) {
                ring_replay_to_ring(&fixed_ring, &heap_ring);
            }
        }
        active_ring = &heap_ring;
        current_mode = KLOG_HEAP_BUFFER;
    }
}

int kvprintf(int level, const char *fmt, va_list args)
{
  if (!fmt || level < min_loglevel) {
    return 0;
  }

  struct line_builder lb = { .len = 0 };
  lb_puts(&lb, level_prefix(level));

  va_list ap;
  va_copy(ap, args);

  for (size_t i = 0; fmt[i] != '\0'; i++) {
    if (fmt[i] != '%') {
      lb_putc(&lb, fmt[i]);
      continue;
    }

    i++;
    if (fmt[i] == '\0') {
      break;
    }

    if (fmt[i] == '%') {
      lb_putc(&lb, '%');
      continue;
    }

    char pad_char = ' ';
    if (fmt[i] == '0') {
      pad_char = '0';
      i++;
    }

    bool left_align = false;
    char pad_chara = ' ';
    for (;;) {
        if (fmt[i] == '-') {
            left_align = true;
            i++;
        } else if (fmt[i] == '0') {
            pad_chara = '0';
            i++;
        } else {
            break;
        }
    }

    int width = 0;
    while (fmt[i] >= '0' && fmt[i] <= '9') {
        width = width * 10 + (fmt[i] - '0');
        i++;
    }

    int precision = -1;
    if (fmt[i] == '.') {
        i++;
        precision = 0;
        while (fmt[i] >= '0' && fmt[i] <= '9') {
            precision = precision * 10 + (fmt[i] - '0');
            i++;
        }
    }

    int length = 0; /* 0 = default, 1 = l, 2 = ll, 3 = z */
    if (fmt[i] == 'l') {
      length = 1;
      i++;
      if (fmt[i] == 'l') {
        length = 2;
        i++;
      }
    } else if (fmt[i] == 'z') {
      length = 3;
      i++;
    }

    char spec = fmt[i];
    if (spec == '\0') {
      break;
    }

    switch (spec) {
    case 'c': {
      char c = (char)va_arg(ap, int);
      lb_putc(&lb, c);
      break;
    }
    case 's': {
      const char *s = va_arg(ap, const char *);
      lb_str_fmt(&lb, s, width, precision, left_align);
      break;
    }
    case 'd':
    case 'i': {
      long long v;
      if (length == 2) {
        v = va_arg(ap, long long);
      } else if (length == 1) {
        v = (long long)va_arg(ap, long);
      } else if (length == 3) {
        v = (long long)va_arg(ap, size_t);
      } else {
        v = (long long)va_arg(ap, int);
      }
      lb_int(&lb, v, width, pad_char);
      break;
    }
    case 'u': {
      unsigned long long v;
      if (length == 2) {
        v = va_arg(ap, unsigned long long);
      } else if (length == 1) {
        v = (unsigned long long)va_arg(ap, unsigned long);
      } else if (length == 3) {
        v = (unsigned long long)va_arg(ap, size_t);
      } else {
        v = (unsigned long long)va_arg(ap, unsigned int);
      }
      lb_uint_fmt(&lb, v, 10, false, width, precision, pad_chara, left_align);
      break;
    }
    case 'x':
    case 'X': {
      bool upper = (spec == 'X');
      unsigned long long v;
      if (length == 2) {
        v = va_arg(ap, unsigned long long);
      } else if (length == 1) {
        v = (unsigned long long)va_arg(ap, unsigned long);
      } else if (length == 3) {
        v = (unsigned long long)va_arg(ap, size_t);
      } else {
        v = (unsigned long long)va_arg(ap, unsigned int);
      }
      lb_uint_fmt(&lb, v, 16, upper, width, precision, pad_chara, left_align);
      break;
    }
    case 'p': {
      uintptr_t ptr = (uintptr_t)va_arg(ap, void *);
      if (ptr == 0) {
        lb_puts(&lb, "(nil)");
      } else {
        lb_puts(&lb, "0x");
        lb_uint(&lb, (unsigned long long)ptr, 16, false,
                (int)(sizeof(uintptr_t) * 2), '0');
      }
      break;
    }
    default:
      lb_putc(&lb, '%');
      if (length == 2) {
        lb_puts(&lb, "ll");
      } else if (length == 1) {
        lb_putc(&lb, 'l');
      } else if (length == 3) {
        lb_putc(&lb, 'z');
      }
      lb_putc(&lb, spec);
      break;
    }
  }

  va_end(ap);
  int written = (int)lb.len;
  lb_flush(&lb);

  return written;
}

int kprintf(int level, const char *fmt, ...)
{
  va_list args;
  va_start(args, fmt);
  int written = kvprintf(level, fmt, args);
  va_end(args);
  return written;
}
