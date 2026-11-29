#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#define PAGE_PRESENT  (1 << 0)
#define PAGE_WRITABLE (1 << 1)
#define PAGE_USER     (1 << 2)
#define PAGE_PWT	  (1 << 3)
#define PAGE_SHARED   (1 << 9)
#define IA32_PAT_MSR 0x277
#define PAT_TYPE_WC  0x01
typedef struct page_directory {
    uint32_t *entries;
    uintptr_t phys_addr;
} page_directory_t;
extern page_directory_t *kernel_dir;
extern page_directory_t *current_dir;
void vmm_init(void);
page_directory_t *vmm_create_address_space(void);
void vmm_destroy_address_space(page_directory_t *dir);
void vmm_map_page(page_directory_t *dir, uintptr_t virt, uintptr_t phys, uint32_t flags);
void vmm_unmap_page(page_directory_t *dir, uintptr_t virt);
uintptr_t vmm_get_phys(page_directory_t *dir, uintptr_t virt);
void vmm_switch_address_space(page_directory_t *dir);
void vmm_set_region_user(page_directory_t *dir, uintptr_t base, size_t size, int writable);
int sys_map_page(uintptr_t virt, uintptr_t phys, uint32_t flags);
bool vmm_is_user_range_mapped(page_directory_t *dir, uintptr_t addr, size_t size, bool write);
bool vmm_copy_user_string(page_directory_t *dir, const char *user_str, char *dst, size_t max_len);
