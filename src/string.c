#include "string.h"
#include <stdint.h>

void *memset(void *dest, int c, size_t n) {
    unsigned char *d = (unsigned char *)dest;
    uint8_t byte_val = (uint8_t)c;

    while (n > 0 && ((uintptr_t)d & 3) != 0) {
        *d++ = byte_val;
        n--;
    }

    uint32_t word_val = byte_val;
    word_val |= (word_val << 8);
    word_val |= (word_val << 16);

    uint32_t *d_words = (uint32_t *)d;
    while (n >= 4) {
        *d_words++ = word_val;
        n -= 4;
    }

    d = (unsigned char *)d_words;
    while (n > 0) {
        *d++ = byte_val;
        n--;
    }

    return dest;
}

void *memcpy(void *dest, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;

    while (n > 0 && ((uintptr_t)d & 3) != 0) {
        *d++ = *s++;
        n--;
    }

    if (((uintptr_t)s & 3) == 0) {
        uint32_t *d_words = (uint32_t *)d;
        const uint32_t *s_words = (const uint32_t *)s;

        while (n >= 4) {
            *d_words++ = *s_words++;
            n -= 4;
        }

        d = (unsigned char *)d_words;
        s = (const unsigned char *)s_words;
    }

    while (n > 0) {
        *d++ = *s++;
        n--;
    }

    return dest;
}

void *memmove(void *dest, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;

    if (d == s || n == 0) {
        return dest;
    }

    // Если области перекрываются и dest находится правее src — копируем с конца
    if (d > s && d < s + n) {
        d += n;
        s += n;
        while (n--) {
            *--d = *--s;
        }
        return dest;
    }

    // Иначе безопасно использовать обычный memcpy
    return memcpy(dest, src, n);
}

int memcmp(const void *s1, const void *s2, size_t n) {
    const unsigned char *p1 = (const unsigned char *)s1;
    const unsigned char *p2 = (const unsigned char *)s2;

    while (n--) {
        if (*p1 != *p2) {
            return *p1 - *p2;
        }
        p1++;
        p2++;
    }
    return 0;
}

size_t strlen(const char *s) {
    const char *p = s;
    while (*p) {
        p++;
    }
    return (size_t)(p - s);
}

int strcmp(const char *s1, const char *s2) {
    while (*s1 && (*s1 == *s2)) {
        s1++;
        s2++;
    }
    return *(const unsigned char *)s1 - *(const unsigned char *)s2;
}

int strncmp(const char *s1, const char *s2, size_t n) {
    while (n && *s1 && (*s1 == *s2)) {
        s1++;
        s2++;
        n--;
    }
    if (n == 0) {
        return 0;
    }
    return *(const unsigned char *)s1 - *(const unsigned char *)s2;
}

char *strcpy(char *dest, const char *src) {
    char *d = dest;
    while ((*d++ = *src++));
    return dest;
}

char *strncpy(char *dest, const char *src, size_t n) {
    char *d = dest;
    while (n && (*d++ = *src++)) {
        n--;
    }
    while (n--) {
        *d++ = '\0';
    }
    return dest;
}
