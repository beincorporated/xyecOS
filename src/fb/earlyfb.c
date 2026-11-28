#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

extern uint8_t *fb_addr;
extern uint32_t fb_width;
extern uint32_t fb_height;
extern uint32_t fb_pitch;
extern uint8_t  fb_bpp;
extern bool     fb_bgr;

static inline uint32_t qoi_read_32(const uint8_t *bytes, size_t *p) {
    uint32_t a = bytes[(*p)++];
    uint32_t b = bytes[(*p)++];
    uint32_t c = bytes[(*p)++];
    uint32_t d = bytes[(*p)++];
    return (a << 24) | (b << 16) | (c << 8) | d;
}

static inline void fb_write_pixel(uint8_t *p, uint8_t r, uint8_t g, uint8_t b, uint8_t bytes_pp, bool is_bgr) {
    if (is_bgr) {
        p[0] = r;
        p[1] = g;
        p[2] = b;
    } else {
        p[0] = b;
        p[1] = g;
        p[2] = r;
    }
    if (bytes_pp == 4) {
        p[3] = 0;
    }
}

static inline void fb_read_pixel(const uint8_t *p, uint8_t *r, uint8_t *g, uint8_t *b, bool is_bgr) {
    if (is_bgr) {
        *r = p[0];
        *g = p[1];
        *b = p[2];
    } else {
        *b = p[0];
        *g = p[1];
        *r = p[2];
    }
}

int earlyfb_draw_qoi(const void *data, size_t size, int32_t dst_x, int32_t dst_y) {
    if (!data || size < 22 || !fb_addr) return -1;
    if (fb_bpp != 24 && fb_bpp != 32) return -1;

    const uint8_t *bytes = (const uint8_t *)data;
    size_t p = 0;

    if (qoi_read_32(bytes, &p) != 0x716f6966) return -1;

    uint32_t img_w = qoi_read_32(bytes, &p);
    uint32_t img_h = qoi_read_32(bytes, &p);
    uint8_t channels = bytes[p++];
    uint8_t colorspace = bytes[p++];
    (void)colorspace;

    if (img_w == 0 || img_h == 0 || (channels != 3 && channels != 4)) {
        return -1;
    }

    const uint8_t bytes_pp = fb_bpp / 8;
    const bool is_bgr = fb_bgr;

    uint8_t index[64][4] = {0};
    uint8_t px[4] = {0, 0, 0, 255};
    int run = 0;
    size_t chunks_len = size - 8;

    for (uint32_t y = 0; y < img_h; y++) {
        int32_t screen_y = dst_y + (int32_t)y;
        if (screen_y >= (int32_t)fb_height) break;

        uint8_t *row_ptr = NULL;
        if (screen_y >= 0) {
            row_ptr = fb_addr + (size_t)screen_y * fb_pitch;
        }

        for (uint32_t x = 0; x < img_w; x++) {
            if (run > 0) {
                run--;
            } else if (p < chunks_len) {
                uint8_t b1 = bytes[p++];

                if (b1 == 0xFE) {
                    if (p + 3 > chunks_len) return -1;
                    px[0] = bytes[p++];
                    px[1] = bytes[p++];
                    px[2] = bytes[p++];
                } else if (b1 == 0xFF) {
                    if (p + 4 > chunks_len) return -1;
                    px[0] = bytes[p++];
                    px[1] = bytes[p++];
                    px[2] = bytes[p++];
                    px[3] = bytes[p++];
                } else {
                    uint8_t tag = b1 & 0xC0;
                    if (tag == 0x00) {
                        uint8_t idx = b1 & 0x3F;
                        px[0] = index[idx][0];
                        px[1] = index[idx][1];
                        px[2] = index[idx][2];
                        px[3] = index[idx][3];
                    } else if (tag == 0x40) {
                        px[0] += ((b1 >> 4) & 0x03) - 2;
                        px[1] += ((b1 >> 2) & 0x03) - 2;
                        px[2] += ( b1       & 0x03) - 2;
                    } else if (tag == 0x80) {
                        if (p >= chunks_len) return -1;
                        uint8_t b2 = bytes[p++];
                        int vg = (b1 & 0x3F) - 32;
                        px[0] += vg - 8 + ((b2 >> 4) & 0x0F);
                        px[1] += vg;
                        px[2] += vg - 8 + (b2 & 0x0F);
                    } else if (tag == 0xC0) {
                        run = (b1 & 0x3F);
                    }
                }

                uint8_t hash = (px[0] * 3 + px[1] * 5 + px[2] * 7 + px[3] * 11) & 63;
                index[hash][0] = px[0];
                index[hash][1] = px[1];
                index[hash][2] = px[2];
                index[hash][3] = px[3];
            }

            int32_t screen_x = dst_x + (int32_t)x;
            if (row_ptr && screen_x >= 0 && screen_x < (int32_t)fb_width) {
                uint8_t *dst_px = row_ptr + (size_t)screen_x * bytes_pp;
                uint8_t a = px[3];

                if (a == 255) {
                    fb_write_pixel(dst_px, px[0], px[1], px[2], bytes_pp, is_bgr);
                } else if (a > 0) {
                    uint8_t bg_r, bg_g, bg_b;
                    fb_read_pixel(dst_px, &bg_r, &bg_g, &bg_b, is_bgr);

                    uint32_t inv_a = 255 - a;
                    uint8_t out_r = (px[0] * a + bg_r * inv_a) / 255;
                    uint8_t out_g = (px[1] * a + bg_g * inv_a) / 255;
                    uint8_t out_b = (px[2] * a + bg_b * inv_a) / 255;

                    fb_write_pixel(dst_px, out_r, out_g, out_b, bytes_pp, is_bgr);
                }
            }
        }
    }

    return 0;
}
