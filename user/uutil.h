#pragma once
#include "sys.h"

static inline void u_buf_reset(char *buf, size_t cap, size_t *pos) {
    if (cap > 0) buf[0] = '\0';
    *pos = 0;
}

static inline void u_buf_char(char *buf, size_t cap, size_t *pos, char c) {
    if (*pos + 1 < cap) {
        buf[(*pos)++] = c;
        buf[*pos] = '\0';
    }
}

static inline void u_buf_str(char *buf, size_t cap, size_t *pos, const char *s) {
    if (!s) return;
    while (*s && *pos + 1 < cap) {
        buf[(*pos)++] = *s++;
    }
    if (cap > 0) buf[*pos] = '\0';
}

static inline void u_buf_u32(char *buf, size_t cap, size_t *pos, uint32_t val) {
    char tmp[12];
    int n = 0;
    if (val == 0) {
        u_buf_char(buf, cap, pos, '0');
        return;
    }
    while (val > 0 && n < 12) {
        tmp[n++] = (char)('0' + (val % 10));
        val /= 10;
    }
    while (n > 0) {
        u_buf_char(buf, cap, pos, tmp[--n]);
    }
}

static inline void u_buf_i32(char *buf, size_t cap, size_t *pos, int32_t val) {
    if (val < 0) {
        u_buf_char(buf, cap, pos, '-');
        u_buf_u32(buf, cap, pos, (uint32_t)(-(int64_t)val));
    } else {
        u_buf_u32(buf, cap, pos, (uint32_t)val);
    }
}

static inline void u_buf_hex(char *buf, size_t cap, size_t *pos, uint32_t val, int digits) {
    static const char hex[] = "0123456789ABCDEF";
    for (int i = digits - 1; i >= 0; i--) {
        u_buf_char(buf, cap, pos, hex[(val >> (i * 4)) & 0xF]);
    }
}

static inline void u_buf_bytes_human(char *buf, size_t cap, size_t *pos, uint64_t bytes) {
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) {
        u_buf_u32(buf, cap, pos, (uint32_t)(bytes / (1024ULL * 1024ULL * 1024ULL)));
        u_buf_str(buf, cap, pos, "G");
    } else if (bytes >= 1024ULL * 1024ULL) {
        u_buf_u32(buf, cap, pos, (uint32_t)(bytes / (1024ULL * 1024ULL)));
        u_buf_str(buf, cap, pos, "M");
    } else if (bytes >= 1024ULL) {
        u_buf_u32(buf, cap, pos, (uint32_t)(bytes / 1024ULL));
        u_buf_str(buf, cap, pos, "K");
    } else {
        u_buf_u32(buf, cap, pos, (uint32_t)bytes);
        u_buf_str(buf, cap, pos, "B");
    }
}
