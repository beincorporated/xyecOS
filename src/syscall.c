#include "idt.h"
#include "screen.h"

void syscall_handler(struct registers* regs) {
	//printf("received syscall %d\n", regs->eax);
}
