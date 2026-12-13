#include <stddef.h>
#include <common.h>

void *k_memcpy(void *dest, const void *src, size_t n) {
    uint8_t *pdest = (uint8_t *)dest;
    const uint8_t *psrc = (const uint8_t *)src;

    for (size_t i = 0; i < n; i++) {
        pdest[i] = psrc[i];
    }

    return dest;
}

void *k_memset(void *s, uint64_t c, size_t n) {
    uint8_t *p = (uint8_t *)s;

    for (size_t i = 0; i < n; i++) {
        p[i] = (uint8_t)c;
    }

    return s;
}

void *k_memmove(void *dest, const void *src, size_t n) {
    uint8_t *pdest = (uint8_t *)dest;
    const uint8_t *psrc = (const uint8_t *)src;

    // If src > dest, copy forward
    if (psrc > pdest) {
        // We can use a larger chunk copy here
        while (n >= 8) {
            *(uint64_t *)pdest = *(uint64_t *)psrc;  // Copy 8 bytes at a time
            pdest += 8;
            psrc += 8;
            n -= 8;
        }
        // Handle remaining bytes (if n is not a multiple of 8)
        while (n--) {
            *pdest++ = *psrc++;
        }
    }
    // If src < dest, copy backward
    else if (psrc < pdest) {
        pdest += n;      // Move to the end of the destination
        psrc += n;       // Move to the end of the source
        while (n >= 8) {
            pdest -= 8;
            psrc -= 8;
            *(uint64_t *)pdest = *(uint64_t *)psrc;  // Copy 8 bytes backward
            n -= 8;
        }
        // Handle remaining bytes (if n is not a multiple of 8)
        while (n--) {
            *(--pdest) = *(--psrc);
        }
    }

    return dest;
}


int k_memcmp(const void *s1, const void *s2, size_t n) {
    const uint8_t *p1 = (const uint8_t *)s1;
    const uint8_t *p2 = (const uint8_t *)s2;

    for (size_t i = 0; i < n; i++) {
        if (p1[i] != p2[i]) {
            return p1[i] < p2[i] ? -1 : 1;
        }
    }

    return 0;
}

#define memcpy k_memcpy
#define memset k_memset
#define memmove k_memove
#define memcmp k_memcmp