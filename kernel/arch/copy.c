#include <mm/copy.h>
#include <util.h>

/*
 * Optional exception-table entry for fault recovery during user-space copies.
 * If your page-fault (#PF) handler checks the faulting RIP against
 * [__start_ex_table, __stop_ex_table) and redirects RIP to `fixup` when the
 * fault came from a user copy, unmapped user pointers safely return -1.
 */
typedef struct extable_entry {
    uint64_t insn;
    uint64_t fixup;
} extable_entry_t;

extern const extable_entry_t __start_ex_table[];
extern const extable_entry_t __stop_ex_table[];

const extable_entry_t *arch_ex_table_lookup(uint64_t rip)
{
    for (const extable_entry_t *e = __start_ex_table; e < __stop_ex_table; e++) {
        if (e->insn == rip) {
            return e;
        }
    }
    return NULL;
}

uint64_t arch_ex_table_find_fixup(uint64_t rip)
{
    for (const extable_entry_t *e = __start_ex_table; e < __stop_ex_table; e++) {
        if (e->insn == rip) {
            return e->fixup;
        }
    }
    return 0;
}

static inline bool arch_has_smap(void)
{
    uint32_t eax = 7, ebx = 0, ecx = 0, edx = 0;
    __asm__ volatile(
        "cpuid"
        : "+a"(eax), "+b"(ebx), "+c"(ecx), "+d"(edx)
    );
    /* CPUID.(EAX=07H, ECX=0):EBX bit 20 indicates SMAP */
    return (ebx & (1u << 20)) != 0;
}

static inline void user_access_begin(bool smap)
{
    if (smap) {
        __asm__ volatile("stac" ::: "memory", "cc");
    }
}

static inline void user_access_end(bool smap)
{
    if (smap) {
        __asm__ volatile("clac" ::: "memory", "cc");
    }
}

/*
 * Fault-guarded byte-by-byte / word-friendly copy from user space into kernel
 * space. Each load instruction is registered in `.ex_table` so an unmapped
 * page fault jumps to `1f` (fixup) and returns -1.
 */
static long raw_copy_from_user_guarded(void *kdst, const void *usrc, size_t len, bool smap)
{
    uint8_t       *dst = (uint8_t *)kdst;
    const uint8_t *src = (const uint8_t *)usrc;
    size_t         i   = 0;
    long           rc  = 0;

    user_access_begin(smap);

    while (i + sizeof(uint64_t) <= len) {
        uint64_t val = 0;
        __asm__ volatile(
            "10:\n\t"
            "movq (%[s]), %[v]\n\t"
            "movq %[v], (%[d])\n\t"
            "jmp 20f\n\t"
            "11:\n\t"
            "movq $-1, %[err]\n\t"
            "jmp 20f\n\t"
            ".pushsection .ex_table, \"a\"\n\t"
            ".align 8\n\t"
            ".quad 10b, 11b\n\t"
            ".popsection\n\t"
            "20:\n\t"
            : [v]"=r"(val), [err]"+r"(rc)
            : [s]"r"(src + i), [d]"r"(dst + i)
            : "memory"
        );
        if (rc != 0) {
            user_access_end(smap);
            return -1;
        }
        i += sizeof(uint64_t);
    }

    while (i < len) {
        uint8_t byte = 0;
        __asm__ volatile(
            "12:\n\t"
            "movb (%[s]), %[b]\n\t"
            "movb %[b], (%[d])\n\t"
            "jmp 21f\n\t"
            "13:\n\t"
            "movq $-1, %[err]\n\t"
            "jmp 21f\n\t"
            ".pushsection .ex_table, \"a\"\n\t"
            ".align 8\n\t"
            ".quad 12b, 13b\n\t"
            ".popsection\n\t"
            "21:\n\t"
            : [b]"=q"(byte), [err]"+r"(rc)
            : [s]"r"(src + i), [d]"r"(dst + i)
            : "memory"
        );
        if (rc != 0) {
            user_access_end(smap);
            return -1;
        }
        i++;
    }

    user_access_end(smap);
    return 0;
}

/*
 * Fault-guarded copy from kernel space into user space. Each store to user
 * memory is registered in `.ex_table` for `#PF` fixup recovery.
 */
static long raw_copy_to_user_guarded(void *udst, const void *ksrc, size_t len, bool smap)
{
    uint8_t       *dst = (uint8_t *)udst;
    const uint8_t *src = (const uint8_t *)ksrc;
    size_t         i   = 0;
    long           rc  = 0;

    user_access_begin(smap);

    while (i + sizeof(uint64_t) <= len) {
        uint64_t val = 0;
        k_memcpy(&val, src + i, sizeof(uint64_t));
        __asm__ volatile(
            "14:\n\t"
            "movq %[v], (%[d])\n\t"
            "jmp 22f\n\t"
            "15:\n\t"
            "movq $-1, %[err]\n\t"
            "jmp 22f\n\t"
            ".pushsection .ex_table, \"a\"\n\t"
            ".align 8\n\t"
            ".quad 14b, 15b\n\t"
            ".popsection\n\t"
            "22:\n\t"
            : [err]"+r"(rc)
            : [v]"r"(val), [d]"r"(dst + i)
            : "memory"
        );
        if (rc != 0) {
            user_access_end(smap);
            return -1;
        }
        i += sizeof(uint64_t);
    }

    while (i < len) {
        uint8_t byte = src[i];
        __asm__ volatile(
            "16:\n\t"
            "movb %[b], (%[d])\n\t"
            "jmp 23f\n\t"
            "17:\n\t"
            "movq $-1, %[err]\n\t"
            "jmp 23f\n\t"
            ".pushsection .ex_table, \"a\"\n\t"
            ".align 8\n\t"
            ".quad 16b, 17b\n\t"
            ".popsection\n\t"
            "23:\n\t"
            : [err]"+r"(rc)
            : [b]"q"(byte), [d]"r"(dst + i)
            : "memory"
        );
        if (rc != 0) {
            user_access_end(smap);
            return -1;
        }
        i++;
    }

    user_access_end(smap);
    return 0;
}

long arch_copy_from_user_raw(void *kdst, const void *usrc, size_t len)
{
    if (len == 0) {
        return 0;
    }
    if (!kdst || !usrc) {
        return -1;
    }
    bool smap = arch_has_smap();
    return raw_copy_from_user_guarded(kdst, usrc, len, smap);
}

long arch_copy_to_user_raw(void *udst, const void *ksrc, size_t len)
{
    if (len == 0) {
        return 0;
    }
    if (!udst || !ksrc) {
        return -1;
    }
    bool smap = arch_has_smap();
    return raw_copy_to_user_guarded(udst, ksrc, len, smap);
}