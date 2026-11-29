#include "vmm.h"
#include "pmm.h"
#include "heap.h"
#include "string.h"
#include "screen.h"
#include "task.h"
#include "io.h"

#define MAX_KERNEL_MAPPED_RAM   0x100000000ULL
#define PAGE_SIZE_4M_FLAG       0x080
#define KERNEL_SPACE_BASE       0xC0000000u
#define KERNEL_PDE_START        (KERNEL_SPACE_BASE >> 22)

static page_directory_t kernel_dir_struct;
page_directory_t *kernel_dir = &kernel_dir_struct;
page_directory_t *current_dir = &kernel_dir_struct;

static size_t kernel_pde_count = 0;

static inline void load_cr3(uint32_t phys) {
    __asm__ volatile ("mov %0, %%cr3" : : "r"(phys) : "memory");
}

static inline void enable_paging_cpu(void) {
    uint32_t cr4, cr0;
    __asm__ volatile ("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= 0x00000010;
    __asm__ volatile ("mov %0, %%cr4" : : "r"(cr4) : "memory");

    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000001;
    __asm__ volatile ("mov %0, %%cr0" : : "r"(cr0) : "memory");
}

static inline void invlpg(uintptr_t vaddr) {
    __asm__ volatile ("invlpg (%0)" : : "r"(vaddr) : "memory");
}

void vmm_init_pat(void) {
    uint32_t eax, ebx, ecx, edx;
    __asm__ volatile ("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1));
    if (!(edx & (1 << 16))) {
        return;
    }

    uint64_t pat = rdmsr(IA32_PAT_MSR);
    pat &= ~(0xFFULL << 8);
    pat |= ((uint64_t)PAT_TYPE_WC << 8);
    wrmsr(IA32_PAT_MSR, pat);
}

void vmm_init(void) {
    kernel_dir->entries = (uint32_t *)pmm_alloc();
    if (!kernel_dir->entries) {
        print("vmm: FATAL OOM в kernel_dir!\n");
        while (1) __asm__ volatile ("hlt");
    }
    kernel_dir->phys_addr = (uintptr_t)kernel_dir->entries;
    memset(kernel_dir->entries, 0, 4096);

    pmm_stats_t stats;
    pmm_stats(&stats);
    uint64_t ram_bytes = (uint64_t)stats.totalram * 1024ULL;

    if (ram_bytes > MAX_KERNEL_MAPPED_RAM || ram_bytes == 0) {
        ram_bytes = MAX_KERNEL_MAPPED_RAM;
    }

    uint64_t aligned_ram = (ram_bytes + 0x3FFFFFULL) & ~0x3FFFFFULL;
    kernel_pde_count = (size_t)(aligned_ram / 0x00400000ULL);
    if (kernel_pde_count > 1024) {
        kernel_pde_count = 1024;
    }

    for (size_t i = KERNEL_PDE_START; i < 1024; i++) {
        uint32_t *pt = (uint32_t *)pmm_alloc();
        if (!pt) {
            print("vmm: FATAL OOM в PT ядра!\n");
            while (1) __asm__ volatile ("hlt");
        }
        memset(pt, 0, 4096);
        kernel_dir->entries[i] = ((uint32_t)pt) | PAGE_PRESENT | PAGE_WRITABLE;
    }

    for (size_t i = KERNEL_PDE_START; i < kernel_pde_count; i++) {
        uint32_t *pt = (uint32_t *)(kernel_dir->entries[i] & ~0xFFF);
        for (size_t j = 0; j < 1024; j++) {
            uintptr_t phys = (i << 22) | (j << 12);
            if (phys < ram_bytes) {
                pt[j] = (uint32_t)phys | PAGE_PRESENT | PAGE_WRITABLE;
            }
        }
    }

    size_t pde4m_count = kernel_pde_count < KERNEL_PDE_START ? kernel_pde_count : KERNEL_PDE_START;
    for (size_t i = 0; i < pde4m_count; i++) {
        uint32_t phys_4m = (uint32_t)(i * 0x00400000ULL);
        kernel_dir->entries[i] = phys_4m | PAGE_PRESENT | PAGE_WRITABLE | PAGE_SIZE_4M_FLAG;
    }

    vmm_init_pat();

    load_cr3(kernel_dir->phys_addr);
    enable_paging_cpu();

    print("vmm: готов\n");
}

void vmm_switch_address_space(page_directory_t *dir) {
    if (!dir) return;
    current_dir = dir;
    load_cr3(dir->phys_addr);
}

void vmm_map_page(page_directory_t *dir, uintptr_t virt, uintptr_t phys, uint32_t flags) {
    virt &= ~0xFFF;
    phys &= ~0xFFF;

    size_t pd_idx = virt >> 22;
    size_t pt_idx = (virt >> 12) & 0x3FF;

    uint32_t *pd = dir->entries;

    int needs_new_pt = 0;
    if (!(pd[pd_idx] & PAGE_PRESENT)) {
        needs_new_pt = 1;
    } else if (pd[pd_idx] & PAGE_SIZE_4M_FLAG) {
        needs_new_pt = 3;
    } else if (dir != kernel_dir && (flags & PAGE_USER) && pd[pd_idx] == kernel_dir->entries[pd_idx]) {
        needs_new_pt = 2;
    }

    if (needs_new_pt == 1) {
        void *new_pt = pmm_alloc();
        if (!new_pt) {
            print("vmm: OOM во время PT alloc!\n");
            return;
        }
        memset(new_pt, 0, 4096);
        pd[pd_idx] = ((uint32_t)new_pt) | PAGE_PRESENT | PAGE_WRITABLE | (flags & PAGE_USER);
    } else if (needs_new_pt == 2) {
        uint32_t *old_pt = (uint32_t *)(pd[pd_idx] & ~0xFFF);
        void *new_pt = pmm_alloc();
        if (!new_pt) {
            print("vmm: OOM во время user PT clone!\n");
            return;
        }
        memcpy(new_pt, old_pt, 4096);
        pd[pd_idx] = ((uint32_t)new_pt) | PAGE_PRESENT | PAGE_WRITABLE | (flags & PAGE_USER);
    } else if (needs_new_pt == 3) {
        uint32_t base_4m = pd[pd_idx] & ~0x3FFFFF;
        uint32_t old_flags = pd[pd_idx] & (PAGE_PRESENT | PAGE_WRITABLE);
        uint32_t *new_pt = (uint32_t *)pmm_alloc();
        if (!new_pt) {
            print("vmm: OOM во время 4M split!\n");
            return;
        }
        for (size_t j = 0; j < 1024; j++) {
            new_pt[j] = (base_4m + j * 4096) | old_flags;
        }
        pd[pd_idx] = ((uint32_t)new_pt) | PAGE_PRESENT | PAGE_WRITABLE | (flags & PAGE_USER);
    } else {
        pd[pd_idx] |= (flags & PAGE_USER);
    }

    uint32_t *pt = (uint32_t *)(pd[pd_idx] & ~0xFFF);
    pt[pt_idx] = phys | (flags & 0xFFF) | PAGE_PRESENT;

    if (current_dir == dir) {
        invlpg(virt);
    }
}

void vmm_unmap_page(page_directory_t *dir, uintptr_t virt) {
    if (!dir) return;
    virt &= ~0xFFF;

    size_t pd_idx = virt >> 22;
    size_t pt_idx = (virt >> 12) & 0x3FF;

    uint32_t *pd = dir->entries;
    if (!(pd[pd_idx] & PAGE_PRESENT) || (pd[pd_idx] & PAGE_SIZE_4M_FLAG)) {
        return;
    }

    uint32_t *pt = (uint32_t *)(pd[pd_idx] & ~0xFFF);
    pt[pt_idx] = 0;

    if (current_dir == dir) {
        invlpg(virt);
    }
}

page_directory_t *vmm_create_address_space(void) {
    page_directory_t *new_dir = (page_directory_t *)kmalloc(sizeof(page_directory_t));
    if (!new_dir) return NULL;

    new_dir->entries = (uint32_t *)pmm_alloc();
    if (!new_dir->entries) {
        kfree(new_dir);
        return NULL;
    }
    new_dir->phys_addr = (uintptr_t)new_dir->entries;
    memset(new_dir->entries, 0, 4096);

    for (size_t i = 0; i < 1024; i++) {
        new_dir->entries[i] = kernel_dir->entries[i];
    }

    return new_dir;
}

void vmm_destroy_address_space(page_directory_t *dir) {
    if (!dir || dir == kernel_dir) return;

    for (size_t i = 0; i < KERNEL_PDE_START; i++) {
        uint32_t pde = dir->entries[i];
        if (pde & PAGE_PRESENT) {
            if (pde == kernel_dir->entries[i] || (pde & PAGE_SIZE_4M_FLAG)) {
                continue;
            }

            uint32_t *pt = (uint32_t *)(pde & ~0xFFF);
            for (size_t j = 0; j < 1024; j++) {
                uint32_t pte = pt[j];
                if ((pte & PAGE_PRESENT) && (pte & PAGE_USER) && !(pte & PAGE_SHARED)) {
                    uintptr_t virt = (i << 22) | (j << 12);
                    uintptr_t phys = pte & ~0xFFF;
                    if (phys != virt) {
                        pmm_free((void *)phys);
                    }
                }
            }

            pmm_free(pt);
        }
    }

    pmm_free(dir->entries);
    kfree(dir);
}

uintptr_t vmm_get_phys(page_directory_t *dir, uintptr_t virt) {
    if (!dir) return 0;

    size_t pd_idx = virt >> 22;
    size_t pt_idx = (virt >> 12) & 0x3FF;

    uint32_t pde = dir->entries[pd_idx];
    if (!(pde & PAGE_PRESENT)) return 0;
    if (pde & PAGE_SIZE_4M_FLAG) {
        return (pde & ~0x3FFFFF) + (virt & 0x3FFFFF);
    }

    uint32_t pte = ((uint32_t *)(pde & ~0xFFF))[pt_idx];
    if (!(pte & PAGE_PRESENT)) return 0;

    return pte & ~0xFFF;
}

void vmm_set_region_user(page_directory_t *dir, uintptr_t base, size_t size, int writable) {
    if (size == 0 || base + size < base) return;

    uintptr_t start = base & ~0xFFF;
    uintptr_t end = (base + size + 0xFFF) & ~0xFFF;
    if (end < start) return;

    uint32_t flags = PAGE_PRESENT | PAGE_USER;
    if (writable) {
        flags |= PAGE_WRITABLE;
    }

    for (uintptr_t addr = start; addr < end; addr += 4096) {
        vmm_map_page(dir, addr, addr, flags);
    }
}

int sys_map_page(uintptr_t virt, uintptr_t phys, uint32_t flags) {
    (void)phys;

    if ((virt & 0xFFF) != 0) {
        return -1;
    }

    if (virt < USER_CODE_BASE) {
        return -2;
    }

    if (virt >= KERNEL_SPACE_BASE) {
        return -4;
    }

    uintptr_t alloc_phys = (uintptr_t)pmm_alloc();
    if (!alloc_phys) {
        return -3;
    }
    memset((void *)alloc_phys, 0, 4096);

    uint32_t page_flags = PAGE_PRESENT | PAGE_USER;
    if (flags & 2) {
        page_flags |= PAGE_WRITABLE;
    }

    page_directory_t *target_dir = current_task ? current_task->page_dir : current_dir;
    vmm_map_page(target_dir, virt, alloc_phys, page_flags);

    return 0;
}

bool vmm_is_user_range_mapped(page_directory_t *dir, uintptr_t addr, size_t size, bool write) {
    if (!dir || size == 0) return false;
    if (addr < USER_CODE_BASE || addr >= KERNEL_SPACE_BASE) return false;
    if (addr + size < addr || addr + size > KERNEL_SPACE_BASE) return false;

    uintptr_t start = addr & ~0xFFF;
    uintptr_t end = (addr + size - 1) & ~0xFFF;

    for (uintptr_t page = start; page <= end; page += 4096) {
        size_t pd_idx = page >> 22;
        size_t pt_idx = (page >> 12) & 0x3FF;

        uint32_t pde = dir->entries[pd_idx];
        if (!(pde & PAGE_PRESENT) || !(pde & PAGE_USER) || (pde & PAGE_SIZE_4M_FLAG)) {
            return false;
        }

        uint32_t *pt = (uint32_t *)(pde & ~0xFFF);
        uint32_t pte = pt[pt_idx];
        if (!(pte & PAGE_PRESENT) || !(pte & PAGE_USER)) {
            return false;
        }
        if (write && !(pte & PAGE_WRITABLE)) {
            return false;
        }

        if (page == 0xFFFFF000u) break;
    }

    return true;
}

bool vmm_copy_user_string(page_directory_t *dir, const char *user_str, char *dst, size_t max_len) {
    if (!dir || !user_str || !dst || max_len == 0) return false;

    uintptr_t addr = (uintptr_t)user_str;
    for (size_t i = 0; i < max_len - 1; i++) {
        uintptr_t cur = addr + i;
        if (!vmm_is_user_range_mapped(dir, cur, 1, false)) {
            dst[0] = '\0';
            return false;
        }
        char c = ((const char *)cur)[0];
        dst[i] = c;
        if (c == '\0') {
            return true;
        }
    }
    dst[max_len - 1] = '\0';
    return true;
}
