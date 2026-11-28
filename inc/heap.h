#pragma once
#include <stddef.h>
#include <stdint.h>
void heap_init(uintptr_t start_addr, size_t initial_pages);
void *kmalloc(size_t size);
void kfree(void *ptr);
