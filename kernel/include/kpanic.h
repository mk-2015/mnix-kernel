#pragma once

#include <arch/idt.h>

void kpanic(const char *file, int line, const struct interrupt_frame *frame, const char *fmt, ...);

#define panic(frame, x, ...) \
do { \
    kpanic(__FILE__, __LINE__, (frame), x __VA_OPT__(,) __VA_ARGS__); \
} while (0)
