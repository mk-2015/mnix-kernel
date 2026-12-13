#include <common.h>
#include <util.h>
#include <limits.h>
#include <stddef.h>

static bool is_space(char c) {
    return c == ' ' || (c >= '\t' && c <= '\r');
}

static int char_to_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return -1;
}

long strtol(const char *restrict nptr, char **restrict endptr, int base) {
    const char *s = nptr;
    while (is_space(*s)) {
        s++;
    }

    bool neg = false;
    if (*s == '-') {
        neg = true;
        s++;
    } else if (*s == '+') {
        s++;
    }

    // Auto-detect base if base == 0
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        base = 16;
    } else if (base == 0) {
        base = (s[0] == '0') ? 8 : 10;
    }

    if (base < 2 || base > 36) {
        if (endptr) *endptr = (char *)nptr;
        return 0;
    }

    unsigned long acc = 0;
    unsigned long cutoff = neg ? (unsigned long)LONG_MAX + 1 : (unsigned long)LONG_MAX;
    unsigned long cutlim = cutoff % (unsigned long)base;
    cutoff /= (unsigned long)base;

    bool any = false;
    bool overflow = false;

    for (;; s++) {
        int d = char_to_digit(*s);
        if (d < 0 || d >= base) break;

        any = true;
        if (overflow || acc > cutoff || (acc == cutoff && (unsigned long)d > cutlim)) {
            overflow = true;
        } else {
            acc = acc * (unsigned long)base + (unsigned long)d;
        }
    }

    if (endptr) {
        *endptr = (char *)(any ? s : nptr);
    }

    if (overflow) {
        return neg ? LONG_MIN : LONG_MAX;
    }
    return neg ? -(long)acc : (long)acc;
}

long atol(const char *nptr) {
    return strtol(nptr, NULL, 10);
}

int atoi(const char *nptr) {
    return (int)strtol(nptr, NULL, 10);
}
