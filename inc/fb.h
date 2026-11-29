#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
void fb_init();
void fb_swap(void);
void fb_swap_rect(int32_t x, int32_t y, int32_t w, int32_t h);
void fb_clear(uint8_t r, uint8_t g, uint8_t b);
void fb_draw_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b);
void fb_draw_rect_rgb(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t rgb);
void fb_draw_rect_outline(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t rgb, int32_t thickness);
void fb_blit_argb32(int32_t dst_x, int32_t dst_y, int32_t w, int32_t h,
                     const uint32_t *src, int32_t src_stride_px, bool use_alpha);
int fb_draw_qoi(const void *data, size_t size, int32_t dst_x, int32_t dst_y);
void fb_draw_char(uint32_t x, uint32_t y, char c, uint32_t fg_rgb, uint32_t bg_rgb, bool transparent_bg);
void fb_draw_string(uint32_t x, uint32_t y, const char *str, uint32_t fg_rgb, uint32_t bg_rgb, bool transparent_bg);
void fb_draw_string_clipped(int32_t x, int32_t y, int32_t clip_x, int32_t clip_y,
                            int32_t clip_w, int32_t clip_h, const char *str,
                            uint32_t fg_rgb, uint32_t bg_rgb, bool transparent_bg);
uint32_t fb_get_width(void);
uint32_t fb_get_height(void);
