#include <common.h>
#include <util.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

char *utoa(unsigned int value, char *str, int base) {
    if (base < 2 || base > 36) {
        *str = '\0';
        return str;
    }

    const char *digits = "0123456789abcdefghijklmnopqrstuvwxyz";
    char *p = str;

    if (value == 0) {
        *p++ = '0';
        *p = '\0';
        return str;
    }

    // Write digits in reverse
    char *start = p;
    while (value > 0) {
        *p++ = digits[value % (unsigned int)base];
        value /= (unsigned int)base;
    }
    *p-- = '\0';

    // Reverse string in place
    while (start < p) {
        char tmp = *start;
        *start++ = *p;
        *p-- = tmp;
    }

    return str;
}

char *itoa(int value, char *str, int base) {
    if (base < 2 || base > 36) {
        *str = '\0';
        return str;
    }

    // Negative sign only applies to base 10 in standard itoa
    if (value < 0 && base == 10) {
        str[0] = '-';
        // Safe negation for INT_MIN
        unsigned int uval = (unsigned int)(-(value + 1)) + 1;
        utoa(uval, str + 1, 10);
        return str;
    }

    return utoa((unsigned int)value, str, base);
}
