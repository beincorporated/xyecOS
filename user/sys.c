#include "sys.h"

static inline int32_t syscall0(uint32_t num) {
    int32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num) : "memory");
    return ret;
}

static inline int32_t syscall1(uint32_t num, uint32_t a1) {
    int32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num), "b"(a1) : "memory");
    return ret;
}

static inline int32_t syscall2(uint32_t num, uint32_t a1, uint32_t a2) {
    int32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num), "b"(a1), "c"(a2) : "memory");
    return ret;
}

static inline int32_t syscall3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3) {
    int32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num), "b"(a1), "c"(a2), "d"(a3) : "memory");
    return ret;
}

static inline int32_t syscall4(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
    int32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(num), "b"(a1), "c"(a2), "d"(a3), "S"(a4) : "memory");
    return ret;
}

void sys_exit(int code) {
    syscall1(1, (uint32_t)code);
    for (;;) {}
}

void sys_sleep(uint32_t ms) {
    syscall1(2, ms);
}

uint32_t sys_get_ticks(void) {
    int32_t ret;
    __asm__ volatile ("int $0x80" : "=a"(ret) : "a"(3) : "memory");
    return (uint32_t)ret;
}

int sys_debug_log(const char *msg) {
    return syscall1(4, (uint32_t)msg);
}

int32_t sys_win_create(win_create_params_t *params) {
    return syscall1(10, (uint32_t)params);
}

int sys_win_destroy(uint32_t win_id) {
    return syscall1(11, win_id);
}

int sys_win_present(uint32_t win_id) {
    return syscall1(12, win_id);
}

int sys_win_poll_event(uint32_t win_id, win_event_t *evt) {
    return syscall2(13, win_id, (uint32_t)evt);
}

int sys_win_wait_event(uint32_t win_id, win_event_t *evt) {
    return syscall2(14, win_id, (uint32_t)evt);
}

int sys_win_set_title(uint32_t win_id, const char *title) {
    return syscall2(15, win_id, (uint32_t)title);
}

int sys_spawn(const char *path) {
    return syscall1(16, (uint32_t)path);
}

int sys_fs_read_file(const char *path, void *buf, uint32_t max_size, uint32_t *out_size) {
    return syscall4(20, (uint32_t)path, (uint32_t)buf, max_size, (uint32_t)out_size);
}

int sys_fs_write_file(const char *path, const void *data, uint32_t size) {
    return syscall3(21, (uint32_t)path, (uint32_t)data, size);
}

int sys_fs_delete_file(const char *path) {
    return syscall1(22, (uint32_t)path);
}

int sys_fs_read_dir(const char *path, fs_dir_entry_t *out_entries, uint32_t max_entries, uint32_t *out_count) {
    return syscall4(23, (uint32_t)path, (uint32_t)out_entries, max_entries, (uint32_t)out_count);
}

int sys_fs_get_size(const char *path) {
    return syscall1(24, (uint32_t)path);
}

int sys_fs_mkdir(const char *path) {
    return syscall1(25, (uint32_t)path);
}

int sys_fs_rmdir(const char *path) {
    return syscall1(26, (uint32_t)path);
}

int sys_fs_stat(const char *path, fs_dir_entry_t *out_entry) {
    return syscall2(27, (uint32_t)path, (uint32_t)out_entry);
}

int sys_fs_info(fs_info_t *out_info) {
    return syscall1(28, (uint32_t)out_info);
}

int sys_disk_count(void) {
    return syscall0(30);
}

int sys_disk_get_info(uint32_t index, disk_info_t *out_info) {
    return syscall2(31, index, (uint32_t)out_info);
}

int sys_disk_read(const char *name, uint64_t lba, uint32_t count, void *buf) {
    disk_rw_params_t params = {
        .name = name,
        .lba = lba,
        .count = count,
        .buf = buf
    };
    return syscall1(32, (uint32_t)&params);
}

int sys_disk_write(const char *name, uint64_t lba, uint32_t count, const void *buf) {
    disk_rw_params_t params = {
        .name = name,
        .lba = lba,
        .count = count,
        .buf = (void *)buf
    };
    return syscall1(33, (uint32_t)&params);
}

int sys_disk_flush(const char *name) {
    return syscall1(34, (uint32_t)name);
}

int sys_disk_rescan(const char *name) {
    return syscall1(35, (uint32_t)name);
}

void *memset(void *dest, int c, size_t n) {
    uint8_t *d = (uint8_t *)dest;
    uint8_t v = (uint8_t)c;
    while (n--) *d++ = v;
    return dest;
}

void *memcpy(void *dest, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dest;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dest;
}

void *memmove(void *dest, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dest;
    const uint8_t *s = (const uint8_t *)src;
    if (d == s || n == 0) return dest;
    if (d > s && d < s + n) {
        d += n;
        s += n;
        while (n--) *--d = *--s;
    } else {
        while (n--) *d++ = *s++;
    }
    return dest;
}

int memcmp(const void *s1, const void *s2, size_t n) {
    const uint8_t *p1 = (const uint8_t *)s1;
    const uint8_t *p2 = (const uint8_t *)s2;
    while (n--) {
        if (*p1 != *p2) return (int)*p1 - (int)*p2;
        p1++;
        p2++;
    }
    return 0;
}

size_t strlen(const char *s) {
    size_t len = 0;
    while (s[len]) len++;
    return len;
}

int strcmp(const char *s1, const char *s2) {
    while (*s1 && (*s1 == *s2)) {
        s1++;
        s2++;
    }
    return (int)(uint8_t)*s1 - (int)(uint8_t)*s2;
}

int strncmp(const char *s1, const char *s2, size_t n) {
    while (n--) {
        if (*s1 != *s2) return (int)(uint8_t)*s1 - (int)(uint8_t)*s2;
        if (*s1 == '\0') return 0;
        s1++;
        s2++;
    }
    return 0;
}

char *strcpy(char *dest, const char *src) {
    char *ret = dest;
    while ((*dest++ = *src++));
    return ret;
}

char *strncpy(char *dest, const char *src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i]; i++) dest[i] = src[i];
    for (; i < n; i++) dest[i] = '\0';
    return dest;
}
