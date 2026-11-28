#pragma once
#include <stdint.h>
void pit_init(uint32_t freq);
void timer_handler();
void sleep(int ms);
