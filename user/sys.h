#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define WIN_FLAG_VISIBLE  (1 << 0)
#define WIN_FLAG_NO_DECOR (1 << 1)

#define KBD_MOD_SHIFT (1 << 0)
#define KBD_MOD_CTRL  (1 << 1)
#define KBD_MOD_ALT   (1 << 2)
#define KBD_MOD_CAPS  (1 << 3)

typedef enum {
    KEY_NONE = 0,
    KEY_ESC = 27,
    KEY_BACKSPACE = 8,
    KEY_TAB = 9,
    KEY_ENTER = '\n',
    KEY_SPACE = ' ',
    KEY_LSHIFT = 256,
    KEY_RSHIFT,
    KEY_LCTRL,
    KEY_RCTRL,
    KEY_LALT,
    KEY_RALT,
    KEY_CAPSLOCK,
    KEY_F1,
    KEY_F2,
    KEY_F3,
    KEY_F4,
    KEY_F5,
    KEY_F6,
    KEY_F7,
    KEY_F8,
    KEY_F9,
    KEY_F10,
    KEY_F11,
    KEY_F12,
    KEY_UP,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_PGUP,
    KEY_PGDN,
    KEY_INSERT,
    KEY_DELETE
} kbd_keycode_t;

typedef enum {
    WIN_EVT_NONE = 0,
    WIN_EVT_CLOSE,
    WIN_EVT_FOCUS,
    WIN_EVT_BLUR,
    WIN_EVT_MOUSE_MOVE,
    WIN_EVT_MOUSE_DOWN,
    WIN_EVT_MOUSE_UP,
    WIN_EVT_KEY_DOWN,
    WIN_EVT_KEY_UP
} win_event_type_t;

typedef struct {
    win_event_type_t type;
    uint32_t win_id;
    int32_t  x;
    int32_t  y;
    uint8_t  buttons;
    uint16_t keycode;
    char     ascii;
    uint8_t  modifiers;
} win_event_t;

typedef struct {
    int32_t  x;
    int32_t  y;
    uint32_t width;
    uint32_t height;
    uint32_t flags;
    const char *title;
    uint32_t *out_canvas;
} win_create_params_t;

void sys_exit(int code);
void sys_sleep(uint32_t ms);
uint32_t sys_get_ticks(void);
int sys_debug_log(const char *msg);

int32_t sys_win_create(win_create_params_t *params);
int sys_win_destroy(uint32_t win_id);
int sys_win_present(uint32_t win_id);
int sys_win_poll_event(uint32_t win_id, win_event_t *evt);
int sys_win_wait_event(uint32_t win_id, win_event_t *evt);
int sys_win_set_title(uint32_t win_id, const char *title);
int sys_spawn(const char *path);

/* Filesystem types and syscalls */
#define FS_ATTR_READ_ONLY 0x01
#define FS_ATTR_HIDDEN    0x02
#define FS_ATTR_SYSTEM    0x04
#define FS_ATTR_VOLUME_ID 0x08
#define FS_ATTR_DIRECTORY 0x10
#define FS_ATTR_ARCHIVE   0x20

typedef struct {
    char     name[13];
    uint32_t size;
    uint32_t first_cluster;
    uint8_t  attr;
    bool     is_dir;
} fs_dir_entry_t;

typedef struct {
    char     dev_name[16];
    uint32_t fat_type;
    uint32_t bytes_per_sector;
    uint32_t sectors_per_cluster;
    uint32_t cluster_size;
    uint32_t total_clusters;
    uint32_t free_clusters;
} fs_info_t;

int sys_fs_read_file(const char *path, void *buf, uint32_t max_size, uint32_t *out_size);
int sys_fs_write_file(const char *path, const void *data, uint32_t size);
int sys_fs_delete_file(const char *path);
int sys_fs_read_dir(const char *path, fs_dir_entry_t *out_entries, uint32_t max_entries, uint32_t *out_count);
int sys_fs_get_size(const char *path);
int sys_fs_mkdir(const char *path);
int sys_fs_rmdir(const char *path);
int sys_fs_stat(const char *path, fs_dir_entry_t *out_entry);
int sys_fs_info(fs_info_t *out_info);

/* Direct disk access types and syscalls */
typedef struct {
    char     name[16];
    uint32_t sector_size;
    uint64_t total_sectors;
    uint8_t  read_only;
    uint8_t  hotplug;
    uint8_t  is_partition;
    uint8_t  reserved;
} disk_info_t;

typedef struct {
    const char *name;
    uint64_t    lba;
    uint32_t    count;
    void       *buf;
} disk_rw_params_t;

int sys_disk_count(void);
int sys_disk_get_info(uint32_t index, disk_info_t *out_info);
int sys_disk_read(const char *name, uint64_t lba, uint32_t count, void *buf);
int sys_disk_write(const char *name, uint64_t lba, uint32_t count, const void *buf);
int sys_disk_flush(const char *name);
int sys_disk_rescan(const char *name);

/* Basic freestanding memory and string helpers */
void  *memset(void *dest, int c, size_t n);
void  *memcpy(void *dest, const void *src, size_t n);
void  *memmove(void *dest, const void *src, size_t n);
int    memcmp(const void *s1, const void *s2, size_t n);
size_t strlen(const char *s);
int    strcmp(const char *s1, const char *s2);
int    strncmp(const char *s1, const char *s2, size_t n);
char  *strcpy(char *dest, const char *src);
char  *strncpy(char *dest, const char *src, size_t n);
