#pragma once
#include <stdint.h>
#include <stddef.h>
int earlyfb_draw_qoi(const void *data, size_t size, int32_t dst_x, int32_t dst_y);
