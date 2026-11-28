#include "io.h"
#include "uart.h"

void serial_init() {
   outb(COMPORT + 1, 0x00);    // disable all interrupts
   outb(COMPORT + 3, 0x80);    // enable DLAB (set baud rate divisor)
   outb(COMPORT + 0, 0x03);    // set divisor to 3 (lo byte) 38400 baud
   outb(COMPORT + 1, 0x00);    //                  (hi byte)
   outb(COMPORT + 3, 0x03);    // 8 bits, no parity, one stop bit
   outb(COMPORT + 2, 0xC7);    // enable FIFO, clear them, with 14-byte threshold
   outb(COMPORT + 4, 0x03);    // IRQs disabled, RTS/DSR set
}

int serial_received() {
   return inb(COMPORT + 5) & 1;
}

char serial_read() {
   while (serial_received() == 0);
   return inb(COMPORT);
}

int serial_transmitempty() {
   return inb(COMPORT + 5) & 0x20;
}

void serial_write(char a) {
	int timeout = 100000;
	while (!serial_transmitempty() && --timeout > 0);
	if (timeout > 0) {
	    outb(COMPORT, a);
	}
}
