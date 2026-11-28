#include "screen.h"
#include "string.h"
#include "pmm.h"
#include <stddef.h>
#include <stdint.h>
#include "multiboot2.h"

#define PAGE_SIZE 4096ULL
#define PMM_MAX_ADDR 0x100000000ULL 

extern uint32_t _kernel_end;

static uint8_t *pmm_bitmap = NULL;
static size_t total_pages = 0;
static size_t free_pages_count = 0;
static size_t first_free_page = 0;

static inline void bitmap_set(size_t page_idx) {
    pmm_bitmap[page_idx / 8] |= (1 << (page_idx % 8));
}

static inline void bitmap_clear(size_t page_idx) {
    pmm_bitmap[page_idx / 8] &= ~(1 << (page_idx % 8));
}

static inline int bitmap_test(size_t page_idx) {
    return (pmm_bitmap[page_idx / 8] & (1 << (page_idx % 8))) != 0;
}

static void pmm_mark_region(uint64_t base, uint64_t size, int used) {
    if (size == 0 || base >= PMM_MAX_ADDR) return;
    if (base + size > PMM_MAX_ADDR) {
        size = PMM_MAX_ADDR - base;
    }

    uint64_t aligned_start, aligned_end;

    if (used) {
        aligned_start = base & ~(PAGE_SIZE - 1);
        aligned_end   = (base + size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    } else {
        aligned_start = (base + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
        aligned_end   = (base + size) & ~(PAGE_SIZE - 1);
    }

    if (aligned_end <= aligned_start) return;

    size_t start_page = (size_t)(aligned_start / PAGE_SIZE);
    size_t end_page   = (size_t)(aligned_end / PAGE_SIZE);

    if (end_page > total_pages) {
        end_page = total_pages;
    }

    for (size_t page = start_page; page < end_page; page++) {
        if (used) {
            if (!bitmap_test(page)) {
                bitmap_set(page);
                if (free_pages_count > 0) free_pages_count--;
            }
        } else {
            if (bitmap_test(page)) {
                bitmap_clear(page);
                free_pages_count++;
                if (page < first_free_page) {
                    first_free_page = page;
                }
            }
        }
    }
}

void pmm_init(struct multiboot_tag_mmap *mmap_tag, uintptr_t mb2_addr, size_t mb2_size) {
    uint64_t maxram = 0;
    uint8_t *end_of_mmap = (uint8_t *)mmap_tag + mmap_tag->size;

    for (uint8_t *ptr = (uint8_t *)mmap_tag->entries;
         ptr < end_of_mmap;
         ptr += mmap_tag->entry_size) {
        struct multiboot_mmap_entry *entry = (struct multiboot_mmap_entry *)ptr;
        if (entry->type == MULTIBOOT_MEMORY_AVAILABLE) {
            uint64_t top = entry->addr + entry->len;
            if (top > maxram) {
                maxram = top;
            }
        }
    }

    if (maxram > PMM_MAX_ADDR || maxram == 0) {
        maxram = PMM_MAX_ADDR;
    }

    total_pages = (size_t)(maxram / PAGE_SIZE);
    first_free_page = total_pages;
    free_pages_count = 0;

    size_t bitmap_size_bytes = (total_pages + 7) / 8;

    uintptr_t safe_start = (uintptr_t)&_kernel_end;
    if ((mb2_addr + mb2_size) > safe_start) {
        safe_start = mb2_addr + mb2_size;
    }

    struct multiboot_tag *tag;
    for (tag = (struct multiboot_tag *)(mb2_addr + 8);
         tag->type != MULTIBOOT_TAG_TYPE_END;
         tag = (struct multiboot_tag *)((uint8_t *)tag + ((tag->size + 7) & ~7))) {
        if (tag->type == MULTIBOOT_TAG_TYPE_MODULE) {
            struct multiboot_tag_module *mod = (struct multiboot_tag_module *)tag;
            if (mod->mod_end > safe_start) {
                safe_start = mod->mod_end;
            }
        }
    }

    pmm_bitmap = (uint8_t *)((safe_start + 0xFFF) & ~0xFFF);
    
    memset(pmm_bitmap, 0xFF, bitmap_size_bytes);

    for (uint8_t *ptr = (uint8_t *)mmap_tag->entries;
         ptr < end_of_mmap;
         ptr += mmap_tag->entry_size) {
        struct multiboot_mmap_entry *entry = (struct multiboot_mmap_entry *)ptr;
        if (entry->type == MULTIBOOT_MEMORY_AVAILABLE) {
            pmm_mark_region(entry->addr, entry->len, 0);
        }
    }

    pmm_mark_region(0x0, 0x100000, 1);                                      // IVT, BIOS, VGA
    pmm_mark_region(0x100000, (uintptr_t)&_kernel_end - 0x100000, 1);       // kernel
    pmm_mark_region(mb2_addr, mb2_size, 1);                                 // mb2
    pmm_mark_region((uintptr_t)pmm_bitmap, bitmap_size_bytes, 1);           // PMM

    for (tag = (struct multiboot_tag *)(mb2_addr + 8);
         tag->type != MULTIBOOT_TAG_TYPE_END;
         tag = (struct multiboot_tag *)((uint8_t *)tag + ((tag->size + 7) & ~7))) {
        if (tag->type == MULTIBOOT_TAG_TYPE_MODULE) {
            struct multiboot_tag_module *mod = (struct multiboot_tag_module *)tag;
            if (mod->mod_end > mod->mod_start) {
                pmm_mark_region(mod->mod_start, mod->mod_end - mod->mod_start, 1);
            }
        }
    }

    print("pmm: готов\n");
    printf("pmm: страницы: %u (%u КиБ / %u МиБ)\n",
           (unsigned int)free_pages_count,
           (unsigned int)(free_pages_count * 4),
           (unsigned int)((free_pages_count * 4) / 1024));
}

void *pmm_alloc(void) {
    if (free_pages_count == 0) {
        print("pmm: НЕДОСТАТОЧНО ПАМЯТИ!!!\n");
        return NULL;
    }

    for (size_t i = first_free_page; i < total_pages; i++) {
        if ((i % 8 == 0) && pmm_bitmap[i / 8] == 0xFF) {
            i += 7;
            continue;
        }

        if (!bitmap_test(i)) {
            bitmap_set(i);
            free_pages_count--;
            first_free_page = i + 1;
            return (void *)(i * PAGE_SIZE);
        }
    }

    print("pmm: НЕДОСТАТОЧНО ПАМЯТИ!!!\n");
    return NULL;
}

void pmm_free(void *ptr) {
    if (!ptr) return;

    uintptr_t addr = (uintptr_t)ptr;
    size_t page = addr / PAGE_SIZE;

    if (page < total_pages) {
        if (bitmap_test(page)) {
            bitmap_clear(page);
            free_pages_count++;
            if (page < first_free_page) {
                first_free_page = page;
            }
        }
    }
}

void *pmm_alloc_contiguous(size_t pages) {
    if (pages == 0 || free_pages_count < pages) return NULL;

    size_t count = 0;
    size_t start_page = 0;

    for (size_t i = first_free_page; i < total_pages; i++) {
        if (!bitmap_test(i)) {
            if (count == 0) {
                start_page = i;
            }
            count++;
            if (count == pages) {
                for (size_t j = start_page; j < start_page + pages; j++) {
                    bitmap_set(j);
                }
                free_pages_count -= pages;
                if (start_page == first_free_page) {
                    first_free_page = start_page + pages;
                }
                return (void *)(start_page * PAGE_SIZE);
            }
        } else {
            count = 0;
        }
    }

    print("pmm: не удалось получить набор страниц\n");
    return NULL;
}

void pmm_free_contiguous(void *ptr, size_t pages) {
    if (!ptr || pages == 0) return;

    uintptr_t addr = (uintptr_t)ptr;
    size_t start_page = addr / PAGE_SIZE;

    for (size_t i = 0; i < pages; i++) {
        size_t page = start_page + i;
        if (page < total_pages && bitmap_test(page)) {
            bitmap_clear(page);
            free_pages_count++;
            if (page < first_free_page) {
                first_free_page = page;
            }
        }
    }
}

size_t pmm_get_free_pages(void) {
    return free_pages_count;
}

void pmm_stats(pmm_stats_t *out_stats) {
    if (!out_stats) return;

    size_t free_p = free_pages_count;
    size_t total_p = total_pages;
    size_t used_p = (total_p >= free_p) ? (total_p - free_p) : 0;

    out_stats->totalpages = total_p;
    out_stats->freepages = free_p;
    out_stats->usedpages = used_p;

    out_stats->totalram = total_p * 4;
    out_stats->freeram = free_p * 4;
    out_stats->usedram = used_p * 4;
}

void pmm_reserve_region(uintptr_t base, size_t size) {
    pmm_mark_region((uint64_t)base, (uint64_t)size, 1);
}
