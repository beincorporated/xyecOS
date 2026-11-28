#pragma once
#include <stdint.h>
#include <stddef.h>
void fb_init();
void fb_swap(void);
void fb_clear(uint8_t r, uint8_t g, uint8_t b);
void fb_draw_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b);
int fb_draw_qoi(const void *data, size_t size, int32_t dst_x, int32_t dst_y);
