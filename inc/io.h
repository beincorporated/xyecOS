#pragma once
#include <stdint.h>

static inline __attribute__((always_inline)) void insw(uint16_t port, void *addr, uint32_t count) {
    __asm__ volatile (
        "cld\n\t"
        "rep insw"
        : "+D"(addr), "+c"(count)
        : "d"(port)
        : "memory"
    );
}

static inline __attribute__((always_inline)) void outsw(uint16_t port, const void *addr, uint32_t count) {
    __asm__ volatile (
        "cld\n\t"
        "rep outsw"
        : "+S"(addr), "+c"(count)
        : "d"(port)
    );
}

static inline __attribute__((always_inline)) uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile ("inb %1, %0"
                      : "=a"(value)
                      : "Nd"(port));
    return value;
}

static inline __attribute__((always_inline)) void outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1"
                      :
                      : "a"(value),
                        "Nd"(port));
}

static inline __attribute__((always_inline)) void io_wait(void) {
    outb(0x80, 0);
}
