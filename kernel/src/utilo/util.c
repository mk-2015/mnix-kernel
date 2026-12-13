#include <stdarg.h>
#include <common.h>
#include <kerror.h>
#include <stddef.h>
#include <util.h>


static void emit_char(char *buf, size_t max, size_t *pos, char c) {
    if (max > 0 && *pos < max - 1) {
        buf[*pos] = c;
    }
    (*pos)++;
}

static void emit_uint(char *buf, size_t max, size_t *pos, uint64_t val,
                      unsigned base, bool uppercase) {
    char tmp[32];
    const char *digits = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";
    size_t i = 0;

    if (val == 0) {
        tmp[i++] = '0';
    } else {
        while (val > 0) {
            tmp[i++] = digits[val % base];
            val /= base;
        }
    }

    while (i > 0) {
        emit_char(buf, max, pos, tmp[--i]);
    }
}

int k_vsnprintf(char *restrict s, size_t n, 
    const char *restrict format, va_list arg) {
    size_t pos = 0;

    for (const char *p = format; *p != '\0'; p++) {
        if (*p != '%') {
            emit_char(s, n, &pos, *p);
            continue;
        }

        p++;
        if (*p == '\0') break;

        // Parse length modifiers (l, ll, z)
        enum { LEN_DEFAULT, LEN_LONG, LEN_LONGLONG, LEN_SIZE } len = LEN_DEFAULT;
        if (*p == 'l') {
            p++;
            if (*p == 'l') {
                len = LEN_LONGLONG;
                p++;
            } else {
                len = LEN_LONG;
            }
        } else if (*p == 'z') {
            len = LEN_SIZE;
            p++;
        }

        switch (*p) {
            case '%':
                emit_char(s, n, &pos, '%');
                break;

            case 'c': {
                char c = (char)va_arg(arg, int);
                emit_char(s, n, &pos, c);
                break;
            }

            case 's': {
                const char *str = va_arg(arg, const char *);
                if (!str) str = "(null)";
                while (*str) {
                    emit_char(s, n, &pos, *str++);
                }
                break;
            }

            case 'd':
            case 'i': {
                int64_t val;
                if (len == LEN_LONGLONG) val = va_arg(arg, long long);
                else if (len == LEN_LONG) val = va_arg(arg, long);
                else if (len == LEN_SIZE) val = (int64_t)va_arg(arg, size_t);
                else val = va_arg(arg, int);

                uint64_t uval;
                if (val < 0) {
                    emit_char(s, n, &pos, '-');
                    // Cast to uint64_t before negating to avoid INT64_MIN UB
                    uval = (uint64_t)(-(val + 1)) + 1;
                } else {
                    uval = (uint64_t)val;
                }
                emit_uint(s, n, &pos, uval, 10, false);
                break;
            }

            case 'u':
            case 'x':
            case 'X': {
                uint64_t val;
                if (len == LEN_LONGLONG) val = va_arg(arg, unsigned long long);
                else if (len == LEN_LONG) val = va_arg(arg, unsigned long);
                else if (len == LEN_SIZE) val = va_arg(arg, size_t);
                else val = va_arg(arg, unsigned int);

                unsigned base = (*p == 'u') ? 10 : 16;
                emit_uint(s, n, &pos, val, base, (*p == 'X'));
                break;
            }

            case 'p': {
                uintptr_t ptr = (uintptr_t)va_arg(arg, void *);
                emit_char(s, n, &pos, '0');
                emit_char(s, n, &pos, 'x');
                emit_uint(s, n, &pos, (uint64_t)ptr, 16, false);
                break;
            }

            default:
                emit_char(s, n, &pos, '%');
                emit_char(s, n, &pos, *p);
                break;
        }
    }

    // Always null-terminate if buffer size > 0
    if (n > 0) {
        size_t term_idx = (pos < n - 1) ? pos : (n - 1);
        s[term_idx] = '\0';
    }

    return (int)pos;
}

int k_strcmp(const char *s1, const char *s2) {
    while (*s1 && (*s1 == *s2)) {
        s1++;
        s2++;
    }
    return *(const unsigned char *)s1 - *(const unsigned char *)s2;
}

int k_strncmp(const char *s1, const char *s2, size_t n) {
    while (n && *s1 && (*s1 == *s2)) {
        s1++;
        s2++;
        n--;
    }
    return n ? *(const unsigned char *)s1 - *(const unsigned char *)s2 : 0;
}

size_t k_strlen(const char *str) {
    size_t len = 0;
    while (str[len]) {
        len++;
    }
    return len;
}

char *k_strcpy(char *dest, const char *src) {
    char *ret = dest;
    while ((*dest++ = *src++));
    return ret;
}

char *k_strncpy(char *dst, const char *src, size_t n)
{
    if (!dst || n == 0) {
        return dst;
    }

    size_t i = 0;
    if (src) {
        while (i < n && src[i] != '\0') {
            dst[i] = src[i];
            i++;
        }
    }
    while (i < n) {
        dst[i] = '\0';
        i++;
    }

    return dst;
}

char *k_strcat(char *dest, const char *src) {
    k_strcpy(dest + k_strlen(dest), src);
    return dest;
}

char *k_strchr(const char *s, int c) {
    while (*s) {
        if (*s == c) {
            return (char *)s;
        }
        s++;
    }
    return NULL;
}

char *k_strrchr(const char *s, int c) {
    char *last = NULL;
    while (*s) {
        if (*s == c) {
            last = (char *)s;
        }
        s++;
    }
    return last;
}

char *k_strstr(const char *haystack, const char *needle) {
    size_t needle_len = k_strlen(needle);
    if (!needle_len) {
        return (char *)haystack;
    }
    while (*haystack) {
        if (*haystack == *needle) {
            if (!k_memcmp(haystack, needle, needle_len)) {
                return (char *)haystack;
            }
        }
        haystack++;
    }
    return NULL;
}

char *k_strtok(const char *str, const char *delim, char **saveptr) {
    if (!saveptr) return NULL;
    if (str) {
        *saveptr = (char *)str;
    }
    if (!*saveptr) {
        return NULL;
    }
    char *token = *saveptr;
    while (*token && k_strchr(delim, *token)) {
        token++;
    }
    if (!*token) {
        *saveptr = NULL;
        return NULL;
    }
    char *p = token;
    while (*p && !k_strchr(delim, *p)) {
        p++;
    }
    if (*p) {
        *p = '\0';
        *saveptr = p + 1;
    } else {
        *saveptr = NULL;
    }
    return token;
}

#define strcmp k_strcmp
#define strncmp k_strncmp
#define strlen k_strlen
#define strcpy k_strcpy
#define strcat k_strcat
#define strchr k_strchr
#define strrchr k_strrchr
#define strstr k_strstr
#define strncpy k_strncpy