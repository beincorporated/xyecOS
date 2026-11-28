#pragma once
#include <stdint.h>
void pic_remap();
int irq_subscribe_pid(uint8_t irq, int pid);
int irq_get_subscriber(uint8_t irq);
