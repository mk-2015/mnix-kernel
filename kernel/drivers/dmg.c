#include <dmg/dmg.h>
#include <stddef.h>

extern struct dmg_subsystem __driver_subsystems_start[];
extern struct dmg_subsystem __driver_subsystems_end[];

static struct dmg_subsystem *g_detected[DMG_MAX_SUBSYSTEMS];
static size_t g_detected_count = 0;
static bool g_dmg_initialized = false;

static bool is_canonical_addr(uintptr_t addr)
{
    uint64_t a = (uint64_t)addr;
    return (a <= 0x00007fffffffffffULL) || (a >= 0xffff800000000000ULL);
}

static bool is_kernel_ptr(uintptr_t addr)
{
    return addr >= 0xffffffff80000000ULL;
}

static bool is_kernel_addr64(uint64_t addr)
{
    return addr >= 0xffffffff80000000ULL;
}

static bool is_valid_fn(const void *fn)
{
    if (!fn) {
        return false;
    }
    return is_kernel_addr64((uint64_t)(uintptr_t)fn);
}

void dmg_init(void)
{
    g_detected_count = 0;
    for (size_t i = 0; i < DMG_MAX_SUBSYSTEMS; i++) {
        g_detected[i] = NULL;
    }
    g_dmg_initialized = true;
}

size_t dmg_detect_subsystems(void)
{
    if (!g_dmg_initialized) {
        dmg_init();
    }

    g_detected_count = 0;

    uint64_t cur = (uint64_t)(uintptr_t)__driver_subsystems_start;
    uint64_t end = (uint64_t)(uintptr_t)__driver_subsystems_end;

    while (cur + sizeof(struct dmg_subsystem) <= end) {
        struct dmg_subsystem *s = (struct dmg_subsystem *)(uintptr_t)cur;
        uint64_t name_addr = (uint64_t)(uintptr_t)s->name;

        if (!is_kernel_addr64(name_addr)) {
            cur += 16;
            continue;
        }

        const char *name = (const char *)(uintptr_t)name_addr;
        if (name[0] == '\0') {
            cur += 16;
            continue;
        }

        if (g_detected_count >= DMG_MAX_SUBSYSTEMS) {
            break;
        }

        s->detected = true;
        s->loaded = false;
        s->last_rc = 0;
        g_detected[g_detected_count++] = s;
        cur += sizeof(struct dmg_subsystem);
    }

    return g_detected_count;
}

static int run_subsystem(struct dmg_subsystem *s)
{
    if (!s || !s->detected) {
        return -1;
    }
    if (s->loaded) {
        return 0;
    }

    if (s->init) {
        if (!is_valid_fn((const void *)s->init)) {
            s->last_rc = -2;
            return -2;
        }
        int rc = s->init();
        s->last_rc = rc;
        if (rc != 0) {
            return rc;
        }
    }

    if (s->probe) {
        if (!is_valid_fn((const void *)s->probe)) {
            s->last_rc = -3;
            return -3;
        }
        int rc = s->probe();
        s->last_rc = rc;
        if (rc != 0) {
            return rc;
        }
    }

    s->loaded = true;
    return 0;
}

static int dmg_load_stage(bool early_only)
{
    if (!g_dmg_initialized) {
        dmg_init();
    }
    if (g_detected_count == 0) {
        dmg_detect_subsystems();
    }

    int failures = 0;
    for (int prio = 0; prio < DMG_PRIO_COUNT; prio++) {
        for (size_t i = 0; i < g_detected_count; i++) {
            struct dmg_subsystem *s = g_detected[i];
            if (!s || (int)s->priority != prio || s->early_boot != early_only) {
                continue;
            }
            if (run_subsystem(s) != 0) {
                failures++;
            }
        }
    }

    return (failures == 0) ? 0 : -1;
}

int dmg_load_early_drivers(void)
{
    return dmg_load_stage(true);
}

int dmg_load_subsystem_drivers(void)
{
    return dmg_load_stage(false);
}

int dmg_load_priority(enum dmg_subsystem_prio priority)
{
    if (!g_dmg_initialized) {
        dmg_init();
    }
    if (g_detected_count == 0) {
        dmg_detect_subsystems();
    }
    if (priority >= DMG_PRIO_COUNT) {
        return -1;
    }

    int failures = 0;
    for (size_t i = 0; i < g_detected_count; i++) {
        struct dmg_subsystem *s = g_detected[i];
        if (s && s->priority == priority) {
            if (run_subsystem(s) != 0) {
                failures++;
            }
        }
    }

    return (failures == 0) ? 0 : -1;
}

size_t dmg_subsystem_count(void)
{
    return g_detected_count;
}

const struct dmg_subsystem *dmg_get_subsystem(size_t index)
{
    if (index >= g_detected_count) {
        return NULL;
    }
    return g_detected[index];
}