#include "gdt.h"
#include "string.h"
#include "screen.h"
#include <stddef.h>

typedef struct {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_middle;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
} __attribute__((packed)) gdt_entry_t;

typedef struct {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed)) gdt_ptr_t;

static gdt_entry_t gdt[6];
static gdt_ptr_t   gdt_ptr;
static tss_entry_t tss;

extern void gdt_flush(uint32_t gdt_ptr_addr);
extern void tss_flush(void);

static void gdt_set_gate(int num, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran) {
    gdt[num].base_low    = (base & 0xFFFF);
    gdt[num].base_middle = (base >> 16) & 0xFF;
    gdt[num].base_high   = (base >> 24) & 0xFF;

    gdt[num].limit_low   = (limit & 0xFFFF);
    gdt[num].granularity = (limit >> 16) & 0x0F;
    gdt[num].granularity |= gran & 0xF0;
    gdt[num].access      = access;
}

void tss_set_kernel_stack(uint32_t stack_top) {
    tss.esp0 = stack_top;
}

void iopb_allow_port(uint16_t port) {
    tss.io_bitmap[port / 8] &= ~(1 << (port % 8));
}

void iopb_deny_port(uint16_t port) {
    tss.io_bitmap[port / 8] |= (1 << (port % 8));
}

void iopb_allow_range(uint16_t start_port, uint16_t count) {
    for (uint32_t p = start_port; p < (uint32_t)start_port + count && p < IOPB_PORTS; p++) {
        iopb_allow_port((uint16_t)p);
    }
}

void gdt_init(void) {
    gdt_ptr.limit = (sizeof(gdt_entry_t) * 6) - 1;
    gdt_ptr.base  = (uint32_t)&gdt;

    gdt_set_gate(0, 0, 0, 0, 0);
    gdt_set_gate(1, 0, 0xFFFFFFFF, 0x9A, 0xCF);
    gdt_set_gate(2, 0, 0xFFFFFFFF, 0x92, 0xCF);
    gdt_set_gate(3, 0, 0xFFFFFFFF, 0xFA, 0xCF);
    gdt_set_gate(4, 0, 0xFFFFFFFF, 0xF2, 0xCF);

    uint32_t tss_base = (uint32_t)&tss;
    uint32_t tss_limit = sizeof(tss_entry_t) - 1;
    memset(&tss, 0, sizeof(tss_entry_t));

    tss.ss0 = GDT_KERNEL_DATA;
    tss.esp0 = 0;

    tss.iomap_base = (uint16_t)offsetof(tss_entry_t, io_bitmap);

    memset(tss.io_bitmap, 0xFF, sizeof(tss.io_bitmap));

    tss.io_bitmap_end = 0xFF;

    gdt_set_gate(5, tss_base, tss_limit, 0x89, 0x00);

    gdt_flush((uint32_t)&gdt_ptr);
    tss_flush();

    print("gdt: готов\n");
}
