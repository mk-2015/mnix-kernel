#pragma once

#include <common.h>
#include <stdarg.h>

#define DEBUG    1
#define INFO     2
#define WARNING  3
#define ERROR    4
#define CRITICAL 5
#define PANIC    6

#define KLOG_FIXED_BUFFER   1
#define KLOG_HEAP_BUFFER    2

void klog_attach_tty(size_t id);
void klog_detach_tty(void);
void init_klog(int kloglevel);
int kvprintf(int level, const char *fmt, va_list args);
int kprintf(int level, const char *fmt, ...);