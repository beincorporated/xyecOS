#include "heap.h"
#include "pmm.h"
#include "vmm.h"
#include "locks.h"
#include "screen.h"
#include <stddef.h>
#include <stdint.h>

#define HEAP_MAGIC 0xDEADBEEF

struct block_header {
    uint32_t magic;
    size_t size;
    int is_free;
    struct block_header *next;
    struct block_header *prev;
    uint32_t padding[3];
};

#define HEADER_SIZE (sizeof(struct block_header))

static struct block_header *heap_start = NULL;
static uintptr_t heap_end_virt = 0;
static spinlock_t heap_lock;

static inline size_t align16(size_t val) {
    return (val + 15) & ~15;
}

static int heap_expand(size_t pages) {
    if (pages == 0) return 1;

    uintptr_t start_virt = heap_end_virt;

    for (size_t i = 0; i < pages; i++) {
        void *phys = pmm_alloc();
        if (!phys) {
            print("куча: не осталось памяти пока расширялся!\n");
            for (size_t j = 0; j < i; j++) {
                uintptr_t rollback_virt = start_virt + (j * 4096);
                vmm_unmap_page(kernel_dir, rollback_virt);
            }
            heap_end_virt = start_virt;
            return 0;
        }

        vmm_map_page(kernel_dir, heap_end_virt, (uintptr_t)phys, PAGE_PRESENT | PAGE_WRITABLE);

        heap_end_virt += 4096;
    }
    return 1;
}

void heap_init(uintptr_t start_addr, size_t initial_pages) {
    if (initial_pages == 0) {
        print("куча: нельзя передать 0 страниц!\n");
        return;
    }

    start_addr = (start_addr + 0xFFF) & ~0xFFF;

    heap_start = (struct block_header *)start_addr;
    heap_end_virt = start_addr;

    if (!heap_expand(initial_pages)) {
        print("куча: ошибка при инициализации кучи\n");
        heap_start = NULL;
        return;
    }

    heap_start->magic = HEAP_MAGIC;
    heap_start->size = (initial_pages * 4096) - HEADER_SIZE;
    heap_start->is_free = 1;
    heap_start->next = NULL;
    heap_start->prev = NULL;
    spinlock_init(&heap_lock);

    printf("куча: готов на 0x%x (размер: %u КиБ)\n",
           (unsigned int)start_addr, (unsigned int)(initial_pages * 4));
}

static void split_block_if_needed(struct block_header *block, size_t size) {
    if (block->size >= size + HEADER_SIZE + 16) {
        struct block_header *split = (struct block_header *)((uint8_t *)block + HEADER_SIZE + size);
        split->magic = HEAP_MAGIC;
        split->size = block->size - size - HEADER_SIZE;
        split->is_free = 1;
        split->next = block->next;
        split->prev = block;

        if (block->next) {
            block->next->prev = split;
        }
        block->next = split;
        block->size = size;
    }
}

static void *kmalloc_impl(size_t size) {
    if (size == 0 || !heap_start) return NULL;

    size = align16(size);
    struct block_header *curr = heap_start;
    struct block_header *last = NULL;

    while (curr != NULL) {
        if (curr->magic != HEAP_MAGIC) {
            print("куча: куча повреждена!\n");
            return NULL;
        }

        if (curr->is_free && curr->size >= size) {
            split_block_if_needed(curr, size);
            curr->is_free = 0;
            return (void *)((uint8_t *)curr + HEADER_SIZE);
        }

        last = curr;
        curr = curr->next;
    }

    struct block_header *target_block = NULL;

    if (last && last->is_free) {
        size_t missing_bytes = size - last->size;
        size_t pages_to_add = (missing_bytes + 4095) / 4096;

        if (!heap_expand(pages_to_add)) {
            return NULL;
        }

        last->size += pages_to_add * 4096;
        target_block = last;
    } else {
        size_t needed_bytes = size + HEADER_SIZE;
        size_t pages_to_add = (needed_bytes + 4095) / 4096;

        uintptr_t old_end = heap_end_virt;
        if (!heap_expand(pages_to_add)) {
            return NULL;
        }

        struct block_header *new_block = (struct block_header *)old_end;
        new_block->magic = HEAP_MAGIC;
        new_block->size = (pages_to_add * 4096) - HEADER_SIZE;
        new_block->is_free = 1;
        new_block->next = NULL;
        new_block->prev = last;

        if (last) {
            last->next = new_block;
        }
        target_block = new_block;
    }

    split_block_if_needed(target_block, size);
    target_block->is_free = 0;
    return (void *)((uint8_t *)target_block + HEADER_SIZE);
}

void *kmalloc(size_t size) {
    spinlock_acquire(&heap_lock);
    void *ptr = kmalloc_impl(size);
    spinlock_release(&heap_lock);
    return ptr;
}

static void kfree_impl(void *ptr) {
    if (!ptr) return;

    struct block_header *header = (struct block_header *)((uint8_t *)ptr - HEADER_SIZE);

    if (header->magic != HEAP_MAGIC) {
        print("куча: невалидный указатель или куча повреждена!\n");
        return;
    }

    if (header->is_free) {
        print("куча: двойное освобождение!\n");
        return;
    }

    header->is_free = 1;

    if (header->next && header->next->is_free) {
        if (header->next->magic != HEAP_MAGIC) {
            print("куча: следующий блок кучи поврежден!\n");
            return;
        }
        header->size += HEADER_SIZE + header->next->size;
        header->next = header->next->next;
        if (header->next) {
            header->next->prev = header;
        }
    }

    if (header->prev && header->prev->is_free) {
        if (header->prev->magic != HEAP_MAGIC) {
            print("куча: предыдущий блок кучи поврежден!\n");
            return;
        }
        header->prev->size += HEADER_SIZE + header->size;
        header->prev->next = header->next;
        if (header->next) {
            header->next->prev = header->prev;
        }
    }
}

void kfree(void *ptr) {
    spinlock_acquire(&heap_lock);
    kfree_impl(ptr);
    spinlock_release(&heap_lock);
}
