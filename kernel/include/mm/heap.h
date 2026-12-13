#pragma once

#include <stddef.h>
#include <stdint.h>

#define HEAP_BASE 0xffff900000000000ULL

int kh_init(void);
size_t kh_size(void);
int kh_resize(size_t new_size);

void *kmalloc(size_t size);
void kfree(void *ptr);
void *kcalloc(size_t nmemb, size_t size);
void *krealloc(void *ptr, size_t new_size);

void kh_dump_stats(void);