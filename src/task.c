#include "task.h"
#include "heap.h"
#include "vmm.h"
#include "pmm.h"
#include "gdt.h"
#include "string.h"
#include "screen.h"
#include "pit.h"

extern void switch_context(uint32_t *old_esp, uint32_t new_esp, uint32_t new_cr3);
extern void enter_user_mode(void);
extern void wm_on_task_exit(uint32_t pid);

task_t *current_task = NULL;
static task_t *task_list_head = NULL;
static uint32_t next_pid = 1;

#define STACK_ZONE_BASE 0xE0000000
#define STACK_ZONE_END  0xEF000000
#define STACK_SLOT_SIZE (TASK_GUARD_SIZE + TASK_STACK_SIZE)
#define STACK_SLOT_MAX  ((STACK_ZONE_END - STACK_ZONE_BASE) / STACK_SLOT_SIZE)

static uintptr_t stack_zone_next = STACK_ZONE_BASE;
static uint32_t stack_free_slots[STACK_SLOT_MAX];
static size_t stack_free_count = 0;

static uintptr_t task_stack_alloc(void) {
    uintptr_t slot;
    if (stack_free_count > 0) {
        slot = stack_free_slots[--stack_free_count];
    } else {
        if (stack_zone_next + STACK_SLOT_SIZE > STACK_ZONE_END) {
            print("задачи: не удалось выделить стек\n");
            return 0;
        }
        slot = stack_zone_next;
        stack_zone_next += STACK_SLOT_SIZE;
    }

    for (uintptr_t off = TASK_GUARD_SIZE; off < STACK_SLOT_SIZE; off += 4096) {
        void *phys = pmm_alloc();
        if (!phys) {
            print("задачи: не удалось выделить стек\n");
            for (uintptr_t back = TASK_GUARD_SIZE; back < off; back += 4096) {
                uintptr_t phys2 = vmm_get_phys(kernel_dir, slot + back);
                vmm_unmap_page(kernel_dir, slot + back);
                if (phys2) pmm_free((void *)phys2);
            }
            stack_free_slots[stack_free_count++] = slot;
            return 0;
        }
        vmm_map_page(kernel_dir, slot + off, (uintptr_t)phys, PAGE_PRESENT | PAGE_WRITABLE);
        memset((void *)(slot + off), 0, 4096);
    }

    return slot + TASK_GUARD_SIZE;
}

static void task_stack_free(void *stack_base) {
    if (!stack_base) return;

    uintptr_t slot = (uintptr_t)stack_base - TASK_GUARD_SIZE;
    if (slot < STACK_ZONE_BASE || slot + STACK_SLOT_SIZE > stack_zone_next ||
        ((slot - STACK_ZONE_BASE) % STACK_SLOT_SIZE) != 0) {
        print("задачи: невалидный стек!\n");
        return;
    }

    for (uintptr_t off = TASK_GUARD_SIZE; off < STACK_SLOT_SIZE; off += 4096) {
        uintptr_t phys = vmm_get_phys(kernel_dir, slot + off);
        vmm_unmap_page(kernel_dir, slot + off);
        if (phys) pmm_free((void *)phys);
    }

    if (stack_free_count < STACK_SLOT_MAX) {
        stack_free_slots[stack_free_count++] = slot;
    }
}

static inline uint32_t irq_save(void) {
    uint32_t eflags;
    __asm__ volatile ("pushf; pop %0; cli" : "=r"(eflags) : : "memory");
    return eflags;
}

static inline void irq_restore(uint32_t eflags) {
    __asm__ volatile ("push %0; popf" : : "r"(eflags) : "memory");
}

void task_init(void) {
    current_task = (task_t *)kmalloc(sizeof(task_t));
    if (!current_task) {
        print("задачи: не удалось расположить память для главной задачи\n");
        return;
    }

    current_task->id = 0;
    current_task->state = TASK_RUNNING;
    current_task->page_dir = kernel_dir;
    current_task->stack_base = NULL;
    current_task->wakeup_tick = 0;
    current_task->next_shm_virt = 0;
    current_task->next = current_task;

    task_list_head = current_task;
    print("задачи: готовы\n");
}

static void task_stub(void (*entry)(void)) {
    __asm__ volatile ("sti");
    entry();
    task_exit(0);
}

static void task_destroy(task_t *t) {
    if (!t || t->id == 0) return;

    wm_on_task_exit(t->id);

    if (t->page_dir && t->page_dir != kernel_dir) {
        vmm_destroy_address_space(t->page_dir);
        t->page_dir = NULL;
    }

    if (t->stack_base) {
        task_stack_free(t->stack_base);
        t->stack_base = NULL;
    }

    kfree(t);
}

static void task_reap_zombies(void) {
    if (!task_list_head) return;

    task_t *prev = task_list_head;
    task_t *curr = task_list_head->next;

    while (curr != task_list_head) {
        if (curr->state == TASK_TERMINATED && curr != current_task) {
            task_t *dead = curr;
            prev->next = curr->next;
            curr = curr->next;
            task_destroy(dead);
        } else {
            prev = curr;
            curr = curr->next;
        }
    }
}

task_t *task_create(void (*entry_point)(void)) {
    task_t *t = (task_t *)kmalloc(sizeof(task_t));
    if (!t) return NULL;

    t->stack_base = (void *)task_stack_alloc();
    if (!t->stack_base) {
        kfree(t);
        return NULL;
    }

    t->state = TASK_READY;
    t->page_dir = kernel_dir;
    t->wakeup_tick = 0;
    t->next_shm_virt = 0;

    uintptr_t top = ((uintptr_t)t->stack_base + TASK_STACK_SIZE) & ~0xF;
    uint32_t *sp = (uint32_t *)top;
    *(--sp) = 0;
    *(--sp) = (uint32_t)entry_point;
    *(--sp) = 0;
    *(--sp) = (uint32_t)task_stub;

    *(--sp) = 0; // ebp
    *(--sp) = 0; // ebx
    *(--sp) = 0; // esi
    *(--sp) = 0; // edi

    t->esp = (uint32_t)sp;

    uint32_t flags = irq_save();
    t->id = next_pid++;
    t->next = task_list_head->next;
    task_list_head->next = t;
    irq_restore(flags);

    return t;
}

static void task_wake_expired(void) {
    if (!task_list_head) return;

    uint32_t now = timer_ticks_get();
    task_t *curr = task_list_head->next;

    while (curr != task_list_head) {
        if (curr->state == TASK_BLOCKED && now >= curr->wakeup_tick) {
            curr->state = TASK_READY;
        }
        curr = curr->next;
    }
}

void schedule(void) {
    if (!current_task) return;

    uint32_t flags = irq_save();

    task_reap_zombies();
    task_wake_expired();

    task_t *prev = current_task;
    if (prev->state == TASK_RUNNING) {
        prev->state = TASK_READY;
    }

    task_t *next = prev->next;
    while (next->state != TASK_READY) {
        next = next->next;
        if (next == prev) {
            if (prev->state == TASK_TERMINATED) {
                next = task_list_head;
                break;
            }
            prev->state = TASK_RUNNING;
            irq_restore(flags);
            return;
        }
    }

    if (next == prev) {
        prev->state = TASK_RUNNING;
        irq_restore(flags);
        return;
    }

    if (next->page_dir) {
        current_dir = next->page_dir;
    }

    current_task = next;
    current_task->state = TASK_RUNNING;

    uint32_t cr3 = next->page_dir ? next->page_dir->phys_addr : kernel_dir->phys_addr;

    if (next->stack_base) {
        uint32_t kstack_top = (uint32_t)next->stack_base + TASK_STACK_SIZE;
        tss_set_kernel_stack(kstack_top);
    }

    switch_context(&prev->esp, next->esp, cr3);

    irq_restore(flags);
}

void task_exit(int code) {
    uint32_t flags = irq_save();
    current_task->state = TASK_TERMINATED;
    irq_restore(flags);

    schedule();

    for (;;) {
        __asm__ volatile ("hlt");
    }
}

void task_sleep(uint32_t ms) {
    if (!current_task) {
        uint32_t end_at = timer_ticks_get() + ms;
        while (timer_ticks_get() < end_at) {
            __asm__ volatile ("hlt");
        }
        return;
    }

    uint32_t flags = irq_save();
    current_task->state = TASK_BLOCKED;
    current_task->wakeup_tick = timer_ticks_get() + ms;
    irq_restore(flags);

    schedule();
}

void task_wait_event_sleep(void) {
    if (!current_task) return;

    uint32_t flags = irq_save();
    current_task->state = TASK_WAITING;
    irq_restore(flags);

    schedule();
}

void task_wake_by_pid(uint32_t pid) {
    if (!task_list_head || pid == 0) return;

    uint32_t flags = irq_save();
    task_t *curr = task_list_head;
    do {
        if (curr->id == pid && curr->state == TASK_WAITING) {
            curr->state = TASK_READY;
            break;
        }
        curr = curr->next;
    } while (curr != task_list_head);
    irq_restore(flags);
}

task_t *task_create_user(void (*entry_point)(void), void *user_stack_top, page_directory_t *pdir) {
    task_t *t = (task_t *)kmalloc(sizeof(task_t));
    if (!t) return NULL;

    t->stack_base = (void *)task_stack_alloc();
    if (!t->stack_base) {
        kfree(t);
        return NULL;
    }

    t->state = TASK_READY;
    t->page_dir = pdir ? pdir : kernel_dir;
    t->wakeup_tick = 0;
    t->next_shm_virt = USER_SHM_BASE;

    uintptr_t top = ((uintptr_t)t->stack_base + TASK_STACK_SIZE) & ~0xF;
    uint32_t *sp = (uint32_t *)top;

    *(--sp) = USER_DS;
    *(--sp) = (uint32_t)user_stack_top;
    *(--sp) = 0x202; // EFLAGS: IF=1
    *(--sp) = USER_CS;
    *(--sp) = (uint32_t)entry_point;

    *(--sp) = (uint32_t)enter_user_mode;
    *(--sp) = 0; // ebp
    *(--sp) = 0; // ebx
    *(--sp) = 0; // esi
    *(--sp) = 0; // edi

    t->esp = (uint32_t)sp;

    uint32_t flags = irq_save();
    t->id = next_pid++;
    t->next = task_list_head->next;
    task_list_head->next = t;
    irq_restore(flags);

    return t;
}

task_t *task_find_by_pid(uint32_t pid) {
    if (!task_list_head || pid == 0) return NULL;

    uint32_t flags = irq_save();
    task_t *curr = task_list_head;
    task_t *found = NULL;

    do {
        if (curr->id == pid && curr->state != TASK_TERMINATED) {
            found = curr;
            break;
        }
        curr = curr->next;
    } while (curr != task_list_head);

    irq_restore(flags);
    return found;
}

int task_spawn(const void *binary_data, size_t size) {
    if (!binary_data || size == 0) return -1;

    page_directory_t *new_dir = vmm_create_address_space();
    if (!new_dir) return -2;

    size_t pages_needed = (size + 4095) / 4096;
    if (pages_needed < 4) {
        pages_needed = 4;
    }

    for (size_t i = 0; i < pages_needed; i++) {
        void *phys_page = pmm_alloc();
        if (!phys_page) {
            vmm_destroy_address_space(new_dir);
            return -3;
        }

        uintptr_t virt_dest = USER_CODE_BASE + (i * 4096);
        vmm_map_page(new_dir, virt_dest, (uintptr_t)phys_page,
                     PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER);

        memset(phys_page, 0, 4096);
        if (i * 4096 < size) {
            size_t bytes_to_copy = size - (i * 4096);
            if (bytes_to_copy > 4096) {
                bytes_to_copy = 4096;
            }
            memcpy(phys_page, (const uint8_t *)binary_data + (i * 4096), bytes_to_copy);
        }
    }

    size_t stack_pages = USER_STACK_SIZE / 4096;
    for (size_t i = 0; i < stack_pages; i++) {
        void *stack_phys = pmm_alloc();
        if (!stack_phys) {
            vmm_destroy_address_space(new_dir);
            return -4;
        }
        memset(stack_phys, 0, 4096);

        vmm_map_page(new_dir, USER_STACK_TOP - (i + 1) * 4096, (uintptr_t)stack_phys,
                     PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER);
    }

    task_t *t = task_create_user((void (*)(void))USER_CODE_BASE, (void *)USER_STACK_TOP, new_dir);
    if (!t) {
        vmm_destroy_address_space(new_dir);
        return -5;
    }

    return (int)t->id;
}
