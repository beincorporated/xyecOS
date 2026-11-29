#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "multiboot2.h"
#include "screen.h"
#include "heap.h"
#include "vmm.h"
#include "string.h"

extern uintptr_t *mb2;

extern uint8_t *fb_addr;
uint8_t *backbuffer = NULL;
extern uint32_t fb_width;
extern uint32_t fb_height;
extern uint32_t fb_pitch;
extern uint8_t  fb_bpp;
extern bool fb_bgr;

void fb_init(void) {
    struct multiboot_tag *tag = (struct multiboot_tag *)((uint8_t *)mb2 + 8);

    while (tag->type != MULTIBOOT_TAG_TYPE_END) {
        if (tag->type == MULTIBOOT_TAG_TYPE_FRAMEBUFFER) {
            struct multiboot_tag_framebuffer *t = (struct multiboot_tag_framebuffer *)tag;
            (void)t;

            size_t fb_size = (size_t)fb_pitch * (size_t)fb_height;

            size_t aligned_size = (fb_size + 0xFFF) & ~0xFFF;
            for (size_t offset = 0; offset < aligned_size; offset += 4096) {
                uintptr_t addr = (uintptr_t)fb_addr + offset;
                vmm_map_page(kernel_dir, addr, addr, PAGE_PRESENT | PAGE_WRITABLE | PAGE_PWT);
            }
            backbuffer = (uint8_t *)kmalloc(fb_size);
            if (backbuffer) {
                memset(backbuffer, 0, fb_size);
                printf("fb: аллоцировал задний буфер на %u КиБ\n", (unsigned int)(fb_size / 1024));
            } else {
                print("fb: не смог аллоцировать задний буфер!\n");
            }
            break;
        }
        tag = (struct multiboot_tag *)((uint8_t *)tag + ((tag->size + 7) & ~7));
    }
}

static inline uint32_t fb_pack_color(uint8_t r, uint8_t g, uint8_t b) {
    if (fb_bpp == 16) {
        if (fb_bgr) {
            return ((uint32_t)(b >> 3) << 11) | ((uint32_t)(g >> 2) << 5) | (uint32_t)(r >> 3);
        }
        return ((uint32_t)(r >> 3) << 11) | ((uint32_t)(g >> 2) << 5) | (uint32_t)(b >> 3);
    }

    if (fb_bgr) {
        return ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
    }
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline void fb_put_pixel_raw(uint32_t x, uint32_t y, uint32_t packed_color) {
    if (x >= fb_width || y >= fb_height) return;
    uint8_t *pixel = backbuffer + y * fb_pitch + x * (fb_bpp / 8);

    if (fb_bpp == 32) {
        *(uint32_t *)pixel = packed_color;
    } else if (fb_bpp == 24) {
        pixel[0] = packed_color & 0xFF;
        pixel[1] = (packed_color >> 8) & 0xFF;
        pixel[2] = (packed_color >> 16) & 0xFF;
    } else if (fb_bpp == 16) {
        *(uint16_t *)pixel = (uint16_t)packed_color;
    }
}

static inline void fb_put_pixel(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b) {
    fb_put_pixel_raw(x, y, fb_pack_color(r, g, b));
}

static inline uint32_t qoi_read_32(const uint8_t *bytes, size_t *p) {
    uint32_t a = bytes[(*p)++];
    uint32_t b = bytes[(*p)++];
    uint32_t c = bytes[(*p)++];
    uint32_t d = bytes[(*p)++];
    return (a << 24) | (b << 16) | (c << 8) | d;
}

static inline void fb_read_pixel_raw(const uint8_t *p, uint8_t *r, uint8_t *g, uint8_t *b) {
    if (fb_bpp == 16) {
        uint16_t c = *(const uint16_t *)p;
        if (fb_bgr) {
            *b = ((c >> 11) & 0x1F) << 3;
            *g = ((c >> 5)  & 0x3F) << 2;
            *r = ( c        & 0x1F) << 3;
        } else {
            *r = ((c >> 11) & 0x1F) << 3;
            *g = ((c >> 5)  & 0x3F) << 2;
            *b = ( c        & 0x1F) << 3;
        }
        return;
    }

    if (fb_bgr) {
        *r = p[0];
        *g = p[1];
        *b = p[2];
    } else {
        *b = p[0];
        *g = p[1];
        *r = p[2];
    }
}

void fb_swap(void) {
    if (!backbuffer || !fb_addr) return;
    memcpy(fb_addr, backbuffer, (size_t)fb_pitch * (size_t)fb_height);
}

void fb_swap_rect(int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!backbuffer || !fb_addr || w <= 0 || h <= 0) return;

    int32_t x0 = x < 0 ? 0 : x;
    int32_t y0 = y < 0 ? 0 : y;
    int32_t x1 = x + w;
    int32_t y1 = y + h;
    if (x1 > (int32_t)fb_width)  x1 = (int32_t)fb_width;
    if (y1 > (int32_t)fb_height) y1 = (int32_t)fb_height;
    if (x0 >= x1 || y0 >= y1) return;

    size_t bytes_pp = fb_bpp / 8;
    size_t row_bytes = (size_t)(x1 - x0) * bytes_pp;
    size_t row_off = (size_t)x0 * bytes_pp;

    for (int32_t ry = y0; ry < y1; ry++) {
        size_t off = (size_t)ry * fb_pitch + row_off;
        memcpy(fb_addr + off, backbuffer + off, row_bytes);
    }
}

uint32_t fb_get_width(void) {
    return fb_width;
}

uint32_t fb_get_height(void) {
    return fb_height;
}

void fb_clear(uint8_t r, uint8_t g, uint8_t b) {
    if (!backbuffer) return;

    size_t fb_size = (size_t)fb_pitch * (size_t)fb_height;
    uint32_t packed = fb_pack_color(r, g, b);

    if (packed == 0) {
        memset(backbuffer, 0, fb_size);
        return;
    }

    if (fb_bpp == 32) {
        for (uint32_t y = 0; y < fb_height; y++) {
            uint32_t *row = (uint32_t *)(backbuffer + y * fb_pitch);
            for (uint32_t x = 0; x < fb_width; x++) {
                row[x] = packed;
            }
        }
    } else if (fb_bpp == 24) {
        uint8_t b0 = packed & 0xFF;
        uint8_t b1 = (packed >> 8) & 0xFF;
        uint8_t b2 = (packed >> 16) & 0xFF;

        for (uint32_t y = 0; y < fb_height; y++) {
            uint8_t *row = backbuffer + y * fb_pitch;
            for (uint32_t x = 0; x < fb_width; x++) {
                row[x * 3 + 0] = b0;
                row[x * 3 + 1] = b1;
                row[x * 3 + 2] = b2;
            }
        }
    } else if (fb_bpp == 16) {
        uint16_t color16 = (uint16_t)packed;
        for (uint32_t y = 0; y < fb_height; y++) {
            uint16_t *row = (uint16_t *)(backbuffer + y * fb_pitch);
            for (uint32_t x = 0; x < fb_width; x++) {
                row[x] = color16;
            }
        }
    }
}

void fb_draw_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b) {
    if (!backbuffer || x >= fb_width || y >= fb_height || w == 0 || h == 0) {
        return;
    }
    if (x + w > fb_width) {
        w = fb_width - x;
    }
    if (y + h > fb_height) {
        h = fb_height - y;
    }

    uint32_t packed = fb_pack_color(r, g, b);

    if (fb_bpp == 32) {
        for (uint32_t row_y = y; row_y < y + h; row_y++) {
            uint32_t *row = (uint32_t *)(backbuffer + row_y * fb_pitch) + x;
            for (uint32_t col_x = 0; col_x < w; col_x++) {
                row[col_x] = packed;
            }
        }
    } else if (fb_bpp == 24) {
        uint8_t b0 = packed & 0xFF;
        uint8_t b1 = (packed >> 8) & 0xFF;
        uint8_t b2 = (packed >> 16) & 0xFF;

        for (uint32_t row_y = y; row_y < y + h; row_y++) {
            uint8_t *row = backbuffer + row_y * fb_pitch + x * 3;
            for (uint32_t col_x = 0; col_x < w; col_x++) {
                row[col_x * 3 + 0] = b0;
                row[col_x * 3 + 1] = b1;
                row[col_x * 3 + 2] = b2;
            }
        }
    } else if (fb_bpp == 16) {
        uint16_t color16 = (uint16_t)packed;
        for (uint32_t row_y = y; row_y < y + h; row_y++) {
            uint16_t *row = (uint16_t *)(backbuffer + row_y * fb_pitch) + x;
            for (uint32_t col_x = 0; col_x < w; col_x++) {
                row[col_x] = color16;
            }
        }
    }
}

void fb_draw_rect_rgb(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t rgb) {
    if (!backbuffer || w <= 0 || h <= 0) return;

    int32_t x0 = x < 0 ? 0 : x;
    int32_t y0 = y < 0 ? 0 : y;
    int32_t x1 = x + w;
    int32_t y1 = y + h;
    if (x1 > (int32_t)fb_width)  x1 = (int32_t)fb_width;
    if (y1 > (int32_t)fb_height) y1 = (int32_t)fb_height;
    if (x0 >= x1 || y0 >= y1) return;

    fb_draw_rect((uint32_t)x0, (uint32_t)y0, (uint32_t)(x1 - x0), (uint32_t)(y1 - y0),
                 (uint8_t)((rgb >> 16) & 0xFF),
                 (uint8_t)((rgb >> 8) & 0xFF),
                 (uint8_t)(rgb & 0xFF));
}

void fb_draw_rect_outline(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t rgb, int32_t thickness) {
    if (w <= 0 || h <= 0 || thickness <= 0) return;
    if (thickness * 2 > w) thickness = w / 2;
    if (thickness * 2 > h) thickness = h / 2;
    if (thickness <= 0) return;

    fb_draw_rect_rgb(x, y, w, thickness, rgb);
    fb_draw_rect_rgb(x, y + h - thickness, w, thickness, rgb);
    fb_draw_rect_rgb(x, y + thickness, thickness, h - 2 * thickness, rgb);
    fb_draw_rect_rgb(x + w - thickness, y + thickness, thickness, h - 2 * thickness, rgb);
}

void fb_blit_argb32(int32_t dst_x, int32_t dst_y, int32_t w, int32_t h,
                     const uint32_t *src, int32_t src_stride_px, bool use_alpha) {
    if (!backbuffer || !src || w <= 0 || h <= 0 || src_stride_px <= 0) return;

    int32_t x0 = dst_x < 0 ? 0 : dst_x;
    int32_t y0 = dst_y < 0 ? 0 : dst_y;
    int32_t x1 = dst_x + w;
    int32_t y1 = dst_y + h;
    if (x1 > (int32_t)fb_width)  x1 = (int32_t)fb_width;
    if (y1 > (int32_t)fb_height) y1 = (int32_t)fb_height;
    if (x0 >= x1 || y0 >= y1) return;

    int32_t src_off_x = x0 - dst_x;
    int32_t src_off_y = y0 - dst_y;
    int32_t copy_w = x1 - x0;
    const uint8_t bytes_pp = fb_bpp / 8;

    for (int32_t sy = y0; sy < y1; sy++) {
        const uint32_t *src_row = src + (src_off_y + (sy - y0)) * src_stride_px + src_off_x;
        uint8_t *dst_row = backbuffer + (size_t)sy * fb_pitch + (size_t)x0 * bytes_pp;

        if (!use_alpha && fb_bpp == 32 && !fb_bgr) {
            uint32_t *dst32 = (uint32_t *)dst_row;
            for (int32_t cx = 0; cx < copy_w; cx++) {
                dst32[cx] = src_row[cx] & 0x00FFFFFFu;
            }
            continue;
        }

        for (int32_t cx = 0; cx < copy_w; cx++) {
            uint32_t px = src_row[cx];
            uint8_t r = (uint8_t)((px >> 16) & 0xFF);
            uint8_t g = (uint8_t)((px >> 8) & 0xFF);
            uint8_t b = (uint8_t)(px & 0xFF);

            if (use_alpha) {
                uint8_t a = (uint8_t)((px >> 24) & 0xFF);
                if (a == 0) continue;
                if (a < 255) {
                    uint8_t bg_r, bg_g, bg_b;
                    fb_read_pixel_raw(dst_row + (size_t)cx * bytes_pp, &bg_r, &bg_g, &bg_b);
                    uint32_t inv_a = 255 - a;
                    r = (uint8_t)((r * a + bg_r * inv_a) / 255);
                    g = (uint8_t)((g * a + bg_g * inv_a) / 255);
                    b = (uint8_t)((b * a + bg_b * inv_a) / 255);
                }
            }

            uint32_t packed = fb_pack_color(r, g, b);
            uint8_t *dp = dst_row + (size_t)cx * bytes_pp;
            if (fb_bpp == 32) {
                *(uint32_t *)dp = packed;
            } else if (fb_bpp == 24) {
                dp[0] = packed & 0xFF;
                dp[1] = (packed >> 8) & 0xFF;
                dp[2] = (packed >> 16) & 0xFF;
            } else if (fb_bpp == 16) {
                *(uint16_t *)dp = (uint16_t)packed;
            }
        }
    }
}

int fb_draw_qoi(const void *data, size_t size, int32_t dst_x, int32_t dst_y) {
    if (!data || size < 22 || !backbuffer) return -1;
    if (fb_bpp != 16 && fb_bpp != 24 && fb_bpp != 32) return -1;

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

    uint8_t index[64][4] = {0};
    uint8_t px[4] = {0, 0, 0, 255};
    int run = 0;
    size_t chunks_len = size - 8;

    for (uint32_t y = 0; y < img_h; y++) {
        int32_t screen_y = dst_y + (int32_t)y;
        if (screen_y >= (int32_t)fb_height) break;

        uint8_t *row_ptr = NULL;
        if (screen_y >= 0) {
            row_ptr = backbuffer + (size_t)screen_y * fb_pitch;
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
                uint8_t a = px[3];
                if (a == 255) {
                    fb_put_pixel_raw((uint32_t)screen_x, (uint32_t)screen_y, fb_pack_color(px[0], px[1], px[2]));
                } else if (a > 0) {
                    uint8_t *dst_px = row_ptr + (size_t)screen_x * bytes_pp;
                    uint8_t bg_r, bg_g, bg_b;
                    fb_read_pixel_raw(dst_px, &bg_r, &bg_g, &bg_b);

                    uint32_t inv_a = 255 - a;
                    uint8_t out_r = (px[0] * a + bg_r * inv_a) / 255;
                    uint8_t out_g = (px[1] * a + bg_g * inv_a) / 255;
                    uint8_t out_b = (px[2] * a + bg_b * inv_a) / 255;

                    fb_put_pixel_raw((uint32_t)screen_x, (uint32_t)screen_y, fb_pack_color(out_r, out_g, out_b));
                }
            }
        }
    }

    return 0;
}

extern const uint8_t ter_psf_start[];
extern const uint8_t ter_psf_end[];

#define PSF1_MAGIC             0x0436
#define PSF1_MODE512           0x01
#define PSF1_MODEHASTAB        0x02
#define PSF1_MODEHASSEQ        0x04

#define PSF2_MAGIC             0x864ab572
#define PSF2_HAS_UNICODE_TABLE 0x01

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  mode;
    uint8_t  charsize;
} psf1_header_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t version;
    uint32_t headersize;
    uint32_t flags;
    uint32_t numglyph;
    uint32_t bytesperglyph;
    uint32_t height;
    uint32_t width;
} psf2_header_t;

static uint32_t utf8_next_codepoint(const char **str) {
    const uint8_t *s = (const uint8_t *)(*str);
    uint8_t c0 = s[0];

    if (c0 < 0x80) {
        (*str) += 1;
        return c0;
    }
    if ((c0 & 0xE0) == 0xC0 && s[1]) {
        (*str) += 2;
        return ((uint32_t)(c0 & 0x1F) << 6) | (s[1] & 0x3F);
    }
    if ((c0 & 0xF0) == 0xE0 && s[1] && s[2]) {
        (*str) += 3;
        return ((uint32_t)(c0 & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
    }
    if ((c0 & 0xF8) == 0xF0 && s[1] && s[2] && s[3]) {
        (*str) += 4;
        return ((uint32_t)(c0 & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) |
               ((uint32_t)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
    }
    (*str) += 1;
    return '?';
}

static uint32_t psf1_find_glyph(const psf1_header_t *hdr, const uint8_t *file_end, uint32_t codepoint) {
    uint32_t numglyph = (hdr->mode & PSF1_MODE512) ? 512 : 256;

    if (!(hdr->mode & (PSF1_MODEHASTAB | PSF1_MODEHASSEQ))) {
        return (codepoint < numglyph) ? codepoint : 0;
    }

    const uint16_t *tab = (const uint16_t *)((const uint8_t *)hdr + sizeof(psf1_header_t) + numglyph * hdr->charsize);
    const uint16_t *end = (const uint16_t *)file_end;
    uint32_t glyph_idx = 0;

    while (tab < end && glyph_idx < numglyph) {
        uint16_t val = *tab++;
        if (val == 0xFFFF) {
            glyph_idx++;
            continue;
        }
        if (val == 0xFFFE) {
            while (tab < end && *tab != 0xFFFF) tab++;
            continue;
        }
        if (val == codepoint) return glyph_idx;
    }
    return 0;
}

static uint32_t psf2_find_glyph(const psf2_header_t *hdr, const uint8_t *file_end, uint32_t codepoint) {
    if (!(hdr->flags & PSF2_HAS_UNICODE_TABLE)) {
        return (codepoint < hdr->numglyph) ? codepoint : 0;
    }

    const uint8_t *tab = (const uint8_t *)hdr + hdr->headersize + (hdr->numglyph * hdr->bytesperglyph);
    uint32_t glyph_idx = 0;

    while (tab < file_end && glyph_idx < hdr->numglyph) {
        if (*tab == 0xFF) {
            glyph_idx++;
            tab++;
            continue;
        }
        if (*tab == 0xFE) {
            while (tab < file_end && *tab != 0xFF) tab++;
            continue;
        }
        const char *p = (const char *)tab;
        uint32_t cp = utf8_next_codepoint(&p);
        tab = (const uint8_t *)p;
        if (cp == codepoint) return glyph_idx;
    }
    return 0;
}

void fb_draw_string(uint32_t x, uint32_t y, const char *str, uint32_t fg_rgb, uint32_t bg_rgb, bool transparent_bg) {
    if (!backbuffer || !str) return;

    const psf1_header_t *h1 = (const psf1_header_t *)ter_psf_start;
    const psf2_header_t *h2 = (const psf2_header_t *)ter_psf_start;

    bool is_psf1 = (h1->magic == PSF1_MAGIC);
    bool is_psf2 = (h2->magic == PSF2_MAGIC);
    if (!is_psf1 && !is_psf2) return;

    const uint8_t *glyphs_base = is_psf1 ? (ter_psf_start + sizeof(psf1_header_t))
                                         : (ter_psf_start + h2->headersize);
    uint32_t width         = is_psf1 ? 8 : h2->width;
    uint32_t height        = is_psf1 ? h1->charsize : h2->height;
    uint32_t bytesperglyph = is_psf1 ? h1->charsize : h2->bytesperglyph;
    uint32_t bytes_per_row = (width + 7) / 8;

    uint32_t fg_packed = fb_pack_color((fg_rgb >> 16) & 0xFF, (fg_rgb >> 8) & 0xFF, fg_rgb & 0xFF);
    uint32_t bg_packed = fb_pack_color((bg_rgb >> 16) & 0xFF, (bg_rgb >> 8) & 0xFF, bg_rgb & 0xFF);

    uint32_t cur_x = x;
    while (*str) {
        if (*str == '\n') {
            cur_x = x;
            y += height;
            str++;
            continue;
        }

        uint32_t cp = utf8_next_codepoint(&str);
        uint32_t idx = is_psf1 ? psf1_find_glyph(h1, ter_psf_end, cp)
                               : psf2_find_glyph(h2, ter_psf_end, cp);
        const uint8_t *glyph = glyphs_base + (idx * bytesperglyph);

        for (uint32_t gy = 0; gy < height; gy++) {
            const uint8_t *row_bits = glyph + (gy * bytes_per_row);
            for (uint32_t gx = 0; gx < width; gx++) {
                uint8_t bit = row_bits[gx / 8] & (0x80 >> (gx % 8));
                if (bit) {
                    fb_put_pixel_raw(cur_x + gx, y + gy, fg_packed);
                } else if (!transparent_bg) {
                    fb_put_pixel_raw(cur_x + gx, y + gy, bg_packed);
                }
            }
        }
        cur_x += width;
    }
}

void fb_draw_char(uint32_t x, uint32_t y, char c, uint32_t fg_rgb, uint32_t bg_rgb, bool transparent_bg) {
    char buf[2] = { c, '\0' };
    fb_draw_string(x, y, buf, fg_rgb, bg_rgb, transparent_bg);
}

void fb_draw_string_clipped(int32_t x, int32_t y, int32_t clip_x, int32_t clip_y,
                            int32_t clip_w, int32_t clip_h, const char *str,
                            uint32_t fg_rgb, uint32_t bg_rgb, bool transparent_bg) {
    if (!backbuffer || !str || clip_w <= 0 || clip_h <= 0) return;

    const psf1_header_t *h1 = (const psf1_header_t *)ter_psf_start;
    const psf2_header_t *h2 = (const psf2_header_t *)ter_psf_start;

    bool is_psf1 = (h1->magic == PSF1_MAGIC);
    bool is_psf2 = (h2->magic == PSF2_MAGIC);
    if (!is_psf1 && !is_psf2) return;

    const uint8_t *glyphs_base = is_psf1 ? (ter_psf_start + sizeof(psf1_header_t))
                                         : (ter_psf_start + h2->headersize);
    uint32_t width         = is_psf1 ? 8 : h2->width;
    uint32_t height        = is_psf1 ? h1->charsize : h2->height;
    uint32_t bytesperglyph = is_psf1 ? h1->charsize : h2->bytesperglyph;
    uint32_t bytes_per_row = (width + 7) / 8;

    uint32_t fg_packed = fb_pack_color((fg_rgb >> 16) & 0xFF, (fg_rgb >> 8) & 0xFF, fg_rgb & 0xFF);
    uint32_t bg_packed = fb_pack_color((bg_rgb >> 16) & 0xFF, (bg_rgb >> 8) & 0xFF, bg_rgb & 0xFF);

    int32_t c_x0 = clip_x < 0 ? 0 : clip_x;
    int32_t c_y0 = clip_y < 0 ? 0 : clip_y;
    int32_t c_x1 = clip_x + clip_w;
    int32_t c_y1 = clip_y + clip_h;
    if (c_x1 > (int32_t)fb_width)  c_x1 = (int32_t)fb_width;
    if (c_y1 > (int32_t)fb_height) c_y1 = (int32_t)fb_height;

    int32_t cur_x = x;
    int32_t cur_y = y;
    while (*str) {
        if (*str == '\n') {
            cur_x = x;
            cur_y += (int32_t)height;
            str++;
            continue;
        }

        uint32_t cp = utf8_next_codepoint(&str);
        if (cur_x >= c_x1) continue;

        uint32_t idx = is_psf1 ? psf1_find_glyph(h1, ter_psf_end, cp)
                               : psf2_find_glyph(h2, ter_psf_end, cp);
        const uint8_t *glyph = glyphs_base + (idx * bytesperglyph);

        for (uint32_t gy = 0; gy < height; gy++) {
            int32_t py = cur_y + (int32_t)gy;
            if (py < c_y0 || py >= c_y1) continue;

            const uint8_t *row_bits = glyph + (gy * bytes_per_row);
            for (uint32_t gx = 0; gx < width; gx++) {
                int32_t px = cur_x + (int32_t)gx;
                if (px < c_x0 || px >= c_x1) continue;

                uint8_t bit = row_bits[gx / 8] & (0x80 >> (gx % 8));
                if (bit) {
                    fb_put_pixel_raw((uint32_t)px, (uint32_t)py, fg_packed);
                } else if (!transparent_bg) {
                    fb_put_pixel_raw((uint32_t)px, (uint32_t)py, bg_packed);
                }
            }
        }
        cur_x += (int32_t)width;
    }
}
