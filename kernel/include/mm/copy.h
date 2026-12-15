#pragma once

#include <common.h>
#include <util.h>

/*
 * Upper bound of user-space virtual address range on x86_64 canonical lower-half.
 * Adjust if your kernel uses a different user/kernel split or higher-half layout.
 */
#ifndef USER_ADDR_MAX
#define USER_ADDR_MAX 0x00007FFFFFFFFFFFULL
#endif

static inline bool access_ok_user(const void *uaddr, size_t len)
{
    uintptr_t start = (uintptr_t)uaddr;
    if (len == 0) {
        return start < USER_ADDR_MAX;
    }
    if (start >= USER_ADDR_MAX) {
        return false;
    }
    /* Guard against unsigned address wrap-around */
    if (len > (USER_ADDR_MAX - start)) {
        return false;
    }
    return true;
}

/*
 * Architecture / VM fault-recovery hooks (implemented in arch/x86_64/copy.c).
 * Replace or wire into your #PF exception handler so faulting user accesses
 * return a non-zero fault status instead of panicking the kernel.
 */
long arch_copy_from_user_raw(void *kdst, const void *usrc, size_t len);
long arch_copy_to_user_raw(void *udst, const void *ksrc, size_t len);

/*
 * Copy `len` bytes from user space (`usrc`) into kernel space (`kdst`).
 * Returns 0 on success, or -1 (swap for -EFAULT once errno codes are wired).
 */
static inline long copy_from_user(void *kdst, const void *usrc, size_t len)
{
    if (!kdst && len > 0) {
        return -1;
    }
    if (!usrc && len > 0) {
        return -1;
    }
    if (len == 0) {
        return 0;
    }
    if (!access_ok_user(usrc, len)) {
        return -1;
    }
    return arch_copy_from_user_raw(kdst, usrc, len);
}

/*
 * Copy `len` bytes from kernel space (`ksrc`) into user space (`udst`).
 * Returns 0 on success, or -1 (swap for -EFAULT once errno codes are wired).
 */
static inline long copy_to_user(void *udst, const void *ksrc, size_t len)
{
    if (!udst && len > 0) {
        return -1;
    }
    if (!ksrc && len > 0) {
        return -1;
    }
    if (len == 0) {
        return 0;
    }
    if (!access_ok_user(udst, len)) {
        return -1;
    }
    return arch_copy_to_user_raw(udst, ksrc, len);
}

/*
 * Copy a NUL-terminated string up to `max_len - 1` bytes from user space
 * (`usrc`) into kernel buffer `kdst`, always NUL-terminating `kdst`.
 * Returns length excluding NUL on success, or -1 on bad pointer / truncation.
 */
static inline long copy_from_user_str(char *kdst, const char *usrc, size_t max_len)
{
    if (!kdst || !usrc || max_len == 0) {
        return -1;
    }
    if (!access_ok_user(usrc, 1)) {
        return -1;
    }

    size_t i = 0;
    while (i < max_len - 1) {
        if (!access_ok_user(usrc + i, 1)) {
            kdst[0] = '\0';
            return -1;
        }
        char c = 0;
        if (arch_copy_from_user_raw(&c, usrc + i, 1) != 0) {
            kdst[0] = '\0';
            return -1;
        }
        kdst[i] = c;
        if (c == '\0') {
            return (long)i;
        }
        i++;
    }

    kdst[0] = '\0';
    return -1;
}

uint64_t arch_ex_table_find_fixup(uint64_t rip);