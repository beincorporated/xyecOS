#pragma once
#include <stdint.h>
void pit_init(uint32_t freq);
void timer_handler();
uint32_t timer_ticks_get(void);
void sleep(int ms);
