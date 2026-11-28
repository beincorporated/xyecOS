#pragma once
#include "multiboot2.h"
#include <stdint.h>
#include <stddef.h>
void pmm_init(struct multiboot_tag_mmap *mmap_tag, uintptr_t mb2_addr, size_t mb2_size);
void *pmm_alloc(void);
void pmm_free(void *ptr);
void *pmm_alloc_contiguous(size_t pages);
void pmm_free_contiguous(void *ptr, size_t pages);
typedef struct {
    size_t totalpages;
    size_t freepages;
    size_t usedpages;
    size_t totalram;
    size_t freeram;
    size_t usedram;
} pmm_stats_t;

void pmm_stats(pmm_stats_t *out_stats);
void pmm_reserve_region(uintptr_t base, size_t size);
