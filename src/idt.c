#include "idt.h"
#include "io.h"
#include "screen.h"
#include "pit.h"
#include "idt.h"
#include "gdt.h"
#include "pic.h"
#include "task.h"
#include <stdint.h>
#include <stddef.h>

struct idt_entry idt[256];
struct idt_ptr   idtr;

isr_func_t isr_table[32] = {
    isr0,  isr1,  isr2,  isr3,  isr4,  isr5,  isr6,  isr7,
    isr8,  isr9,  isr10, isr11, isr12, isr13, isr14, isr15,
    isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23,
    isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
};

static irq_handler_t irq_callbacks[16] = { 0 };

void irq_install_handler(uint8_t irq, irq_handler_t handler) {
    if (irq < 16) {
        irq_callbacks[irq] = handler;
    }
}

void irq_uninstall_handler(uint8_t irq) {
    if (irq < 16) {
        irq_callbacks[irq] = NULL;
    }
}

isr_func_t irq_table[16] = {
    irq0, irq1, irq2, irq3, irq4, irq5, irq6, irq7,
    irq8, irq9, irq10, irq11, irq12, irq13, irq14, irq15
};
static inline uint32_t read_cr2(void) {
    uint32_t val;
    __asm__ volatile ("mov %%cr2, %0" : "=r"(val));
    return val;
}
void isr_handler(struct registers* regs) {
    if (regs->int_no >= 32 && regs->int_no <= 47) {
        uint8_t irq = regs->int_no - 32;
        if (irq >= 8) {
     		outb(0xA0, 0x20);
   		}
        outb(0x20, 0x20);
        if (irq_callbacks[irq]) {
            irq_callbacks[irq]();
        }
        return;
    }
    if ((regs->cs & 3) == 3) {
        printf("ошибка в пространстве пользователя!\n");
    	printf("прерывание: %d, код ошибки: %x\n", regs->int_no, regs->err_code);
    	printf("eip: %x  cs: %x  eflags: %x  esp: %x\n", regs->eip, regs->cs, regs->eflags, regs->user_esp);
    	printf("eax: %x  ebx: %x  ecx: %x  edx: %x\n", regs->eax, regs->ebx, regs->ecx, regs->edx);
		if (regs->int_no == 14) {
    		uint32_t fault_addr, cr3_val;
    		__asm__ volatile("mov %%cr2, %0" : "=r"(fault_addr));
    		__asm__ volatile("mov %%cr3, %0" : "=r"(cr3_val));
    		
    		size_t pde_i = fault_addr >> 22;
    		size_t pte_i = (fault_addr >> 12) & 0x3FF;
    		
    		uint32_t *pde_ptr = (uint32_t *)cr3_val;
    		uint32_t pde_val = pde_ptr[pde_i];
    		uint32_t *pte_ptr = (uint32_t *)(pde_val & ~0xFFF);
    		uint32_t pte_val = pte_ptr[pte_i];
    		
    		printf("CR2=%x CR3=%x PDE[%d]=%x PTE[%d]=%x\n", 
    		       fault_addr, cr3_val, pde_i, pde_val, pte_i, pte_val);
    	}
    	task_exit(1024 + regs->int_no);
        return;
    }
    printf("\n+-- ошибка! --+\n");
    printf("прерывание: %d, код ошибки: %x\n", regs->int_no, regs->err_code);
    printf("eip: %x  cs: %x  eflags: %x\n", regs->eip, regs->cs, regs->eflags);
    printf("eax: %x  ebx: %x  ecx: %x  edx: %x\n", regs->eax, regs->ebx, regs->ecx, regs->edx);
	if (regs->int_no == 14) {
	    uint32_t fault_addr = read_cr2();
	    int present = regs->err_code & 1;
	    int write   = regs->err_code & 2;
	    int user    = regs->err_code & 4;
	
	    printf("Page Fault at %x (%s %s in %s mode)\n",
	           fault_addr,
	           present ? "protection violation" : "not present",
	           write   ? "writing" : "reading",
	           user    ? "user" : "kernel");
	}
    for (;;) {
        __asm__ volatile ("hlt");
    }
}
void idt_set_gate(int num, uint32_t handler, uint16_t sel, uint8_t flags) {
    idt[num].offset_low  = handler & 0xFFFF;
    idt[num].offset_high = (handler >> 16) & 0xFFFF;
    idt[num].selector    = sel;
    idt[num].zero        = 0;
    idt[num].type_attr   = flags;
}
void idt_init() {
    idtr.limit = sizeof(idt) - 1;
    idtr.base  = (uint32_t)&idt;
    for (int i = 0; i < 256; i++) {
        idt_set_gate(i, 0, 0, 0);
    }
    for (int i = 0; i < 32; i++) {
        idt_set_gate(i, (uint32_t)isr_table[i], GDT_KERNEL_CODE, 0x8E);
    }
    for (int i = 0; i < 16; i++) {
        idt_set_gate(32 + i, (uint32_t)irq_table[i], GDT_KERNEL_CODE, 0x8E);
    }
    idt_set_gate(128, (uint32_t)isr128, GDT_KERNEL_CODE, 0xEE);
    __asm__ volatile ("lidt %0" : : "m"(idtr));
    print("idt: готов\n");
}
