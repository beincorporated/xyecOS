#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "sys.h"

typedef struct {
    int32_t  id;
    uint32_t width;
    uint32_t height;
    uint32_t *canvas;
} gui_window_t;

bool gui_create_window(gui_window_t *win, int32_t x, int32_t y,
                       uint32_t w, uint32_t h, const char *title);
void gui_destroy_window(gui_window_t *win);
void gui_present(gui_window_t *win);

void gui_clear(gui_window_t *win, uint32_t argb);
void gui_put_pixel(gui_window_t *win, int32_t x, int32_t y, uint32_t argb);
void gui_fill_rect(gui_window_t *win, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t argb);
void gui_draw_rect(gui_window_t *win, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t argb);
void gui_fill_circle(gui_window_t *win, int32_t cx, int32_t cy, int32_t r, uint32_t argb);
void gui_draw_char(gui_window_t *win, int32_t x, int32_t y, char c, uint32_t fg, int32_t scale);
void gui_draw_text(gui_window_t *win, int32_t x, int32_t y, const char *str, uint32_t fg, int32_t scale);
int gui_text_width(const char *str);
void gui_draw_button(gui_window_t *win, int32_t x, int32_t y, int32_t w, int32_t h,
                     const char *label, uint32_t bg, uint32_t border, uint32_t fg);
bool gui_hit_rect(int32_t px, int32_t py, int32_t x, int32_t y, int32_t w, int32_t h);
