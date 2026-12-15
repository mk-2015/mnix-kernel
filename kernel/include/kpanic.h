#pragma once

#include <arch/idt.h>

void kpanic(const char *file, int line, const struct interrupt_frame *frame, const char *fmt, ...);
void     kpanic_stop_if_remote(void);
uint32_t kpanic_owner_cpu(void);
bool     kpanic_in_progress(void);

#define panic(frame, x, ...) \
do { \
    kpanic(__FILE__, __LINE__, (frame), x __VA_OPT__(,) __VA_ARGS__); \
} while (0)
