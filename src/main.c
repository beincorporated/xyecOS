#include "uart.h"
#include "screen.h"
#include "config.h"
void kmain() {
	serial_init();
	printf("ядро:\nядро:  ХУЕСОС версии %s\nядро:\n", CONF_VERSION);
	while (1);
}
