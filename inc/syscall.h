#pragma once
#include <stdint.h>

#define SYS_EXIT           1
#define SYS_SLEEP          2
#define SYS_GET_TICKS      3
#define SYS_DEBUG_LOG      4

#define SYS_WIN_CREATE     10
#define SYS_WIN_DESTROY    11
#define SYS_WIN_PRESENT    12
#define SYS_WIN_POLL_EVENT 13
#define SYS_WIN_WAIT_EVENT 14
#define SYS_WIN_SET_TITLE  15
#define SYS_SPAWN          16

/* Filesystem syscalls */
#define SYS_FS_READ_FILE   20
#define SYS_FS_WRITE_FILE  21
#define SYS_FS_DELETE_FILE 22
#define SYS_FS_READ_DIR    23
#define SYS_FS_GET_SIZE    24
#define SYS_FS_MKDIR       25
#define SYS_FS_RMDIR       26
#define SYS_FS_STAT        27
#define SYS_FS_INFO        28

/* Direct disk access syscalls */
#define SYS_DISK_COUNT     30
#define SYS_DISK_GET_INFO  31
#define SYS_DISK_READ      32
#define SYS_DISK_WRITE     33
#define SYS_DISK_FLUSH     34
#define SYS_DISK_RESCAN    35

typedef struct {
    char     dev_name[16];
    uint32_t fat_type;
    uint32_t bytes_per_sector;
    uint32_t sectors_per_cluster;
    uint32_t cluster_size;
    uint32_t total_clusters;
    uint32_t free_clusters;
} fs_info_t;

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
