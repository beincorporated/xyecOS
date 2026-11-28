#pragma once
#include <stdint.h>

struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  zero;
    uint8_t  type_attr;
    uint16_t offset_high;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

struct registers {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
    uint32_t int_no, err_code;
    uint32_t eip, cs, eflags;
    uint32_t user_esp, user_ss;
} __attribute__((packed));

typedef void (*isr_func_t)(void);

extern void isr0(void);   extern void isr1(void);   extern void isr2(void);   extern void isr3(void);
extern void isr4(void);   extern void isr5(void);   extern void isr6(void);   extern void isr7(void);
extern void isr8(void);   extern void isr9(void);   extern void isr10(void);  extern void isr11(void);
extern void isr12(void);  extern void isr13(void);  extern void isr14(void);  extern void isr15(void);
extern void isr16(void);  extern void isr17(void);  extern void isr18(void);  extern void isr19(void);
extern void isr20(void);  extern void isr21(void);  extern void isr22(void);  extern void isr23(void);
extern void isr24(void);  extern void isr25(void);  extern void isr26(void);  extern void isr27(void);
extern void isr28(void);  extern void isr29(void);  extern void isr30(void);  extern void isr31(void);

extern void isr80_handler(void);
extern void tss_init(void);

extern void irq0(void);   extern void irq1(void);   extern void irq2(void);   extern void irq3(void);
extern void irq4(void);   extern void irq5(void);   extern void irq6(void);   extern void irq7(void);
extern void irq8(void);   extern void irq9(void);   extern void irq10(void);  extern void irq11(void);
extern void irq12(void);  extern void irq13(void);  extern void irq14(void);  extern void irq15(void);

extern void isr128(void);

extern struct idt_entry idt[256];
extern struct idt_ptr   idtr;
extern isr_func_t       isr_table[32];
extern isr_func_t       irq_table[16];

typedef void (*irq_handler_t)(void);

void irq_install_handler(uint8_t irq, irq_handler_t handler);
void irq_uninstall_handler(uint8_t irq);

void idt_init(void);
