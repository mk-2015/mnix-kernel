#pragma once

#include <common.h>
#include <boot/limine.h>

#define SMP_MAX_CPUS 256

struct cpu_local {
    uint32_t cpu_index;
    uint32_t lapic_id;
    bool     is_bsp;
    bool     online;
};

void              smp_init(void);
uint32_t          smp_cpu_count(void);
uint32_t          smp_online_count(void);
const struct cpu_local *smp_get_cpu(uint32_t index);
uint32_t smp_this_cpu_index(void);