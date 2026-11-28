#include <stdint.h>
#include "screen.h"
#include "io.h"
#include "idt.h"
#include "pmm.h"
#include "task.h"
#define PIT_BASE_FREQUENCY 1193182
#define PIT_COMMAND_PORT   0x43
#define PIT_CHANNEL0_PORT  0x40

static volatile uint32_t timer_ticks = 0;

void timer_handler();

void pit_init(uint32_t freq) {
    uint32_t divisor = PIT_BASE_FREQUENCY / freq;
    outb(PIT_COMMAND_PORT, 0x36);
    outb(PIT_CHANNEL0_PORT, (uint8_t)(divisor & 0xFF));
    outb(PIT_CHANNEL0_PORT, (uint8_t)((divisor >> 8) & 0xFF));
	irq_install_handler(0, timer_handler);

    printf("pit: готов на %d гц (делитель %d)\n", freq, divisor);
}

void timer_handler() {
	timer_ticks++;
	schedule();
}

void sleep(int ms) {
	uint32_t end_at = timer_ticks + ms; 
	while (timer_ticks < end_at) {
		__asm__ volatile ("hlt");
	}
}
