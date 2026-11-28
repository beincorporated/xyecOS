#pragma once
#include <stdint.h>

#define GDT_KERNEL_CODE 0x08
#define GDT_KERNEL_DATA 0x10
#define GDT_USER_CODE   0x18
#define GDT_USER_DATA   0x20
#define GDT_TSS         0x28
#define USER_CS         (GDT_USER_CODE | 3)
#define USER_DS         (GDT_USER_DATA | 3)
#define IOPB_PORTS 65536
#define IOPB_SIZE  (IOPB_PORTS / 8)

typedef struct {
    uint32_t prev_tss;
    uint32_t esp0;
    uint32_t ss0;
    uint32_t esp1;
    uint32_t ss1;
    uint32_t esp2;
    uint32_t ss2;
    uint32_t cr3;
    uint32_t eip;
    uint32_t eflags;
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t es, cs, ss, ds, fs, gs;
    uint32_t ldt;
    uint16_t trap;
    uint16_t iomap_base;
    uint8_t  io_bitmap[IOPB_SIZE];
    uint8_t  io_bitmap_end; // always 0xFF
} __attribute__((packed)) tss_entry_t;

void gdt_init(void);
void tss_set_kernel_stack(uint32_t stack_top);
void iopb_allow_port(uint16_t port);
void iopb_deny_port(uint16_t port);
void iopb_allow_range(uint16_t start_port, uint16_t count);
