#pragma once
#include <stdatomic.h>
#include <stdint.h>
typedef struct {
    atomic_flag locked;
    uint32_t eflags;
} spinlock_t;

static inline void spinlock_init(spinlock_t *lock) {
    atomic_flag_clear(&lock->locked);
    lock->eflags = 0;
}

static inline void spinlock_acquire(spinlock_t *lock) {
    uint32_t flags;
    __asm__ volatile ("pushf; pop %0; cli" : "=r"(flags) : : "memory");

    while (atomic_flag_test_and_set_explicit(&lock->locked, memory_order_acquire)) {
        __asm__ volatile ("pause" : : : "memory");
    }

    lock->eflags = flags;
}

static inline void spinlock_release(spinlock_t *lock) {
    uint32_t flags = lock->eflags;
    atomic_flag_clear_explicit(&lock->locked, memory_order_release);
    __asm__ volatile ("push %0; popf" : : "r"(flags) : "memory");
}
