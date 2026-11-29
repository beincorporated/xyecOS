#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "drivelayer.h"

typedef enum {
    FAT_TYPE_12 = 12,
    FAT_TYPE_16 = 16,
    FAT_TYPE_32 = 32
} fat_type_t;

typedef struct {
    block_device_t *dev;
    fat_type_t type;

    uint32_t bytes_per_sector;
    uint32_t sectors_per_cluster;
    uint32_t cluster_size;

    uint32_t fat_start_lba;
    uint32_t fat_size_sectors;
    uint32_t num_fats;

    uint32_t root_dir_start_lba; // FAT12/16
    uint32_t root_dir_sectors;   // FAT12/16 (0 for FAT32)
    uint32_t root_cluster;       // FAT32

    uint32_t data_start_lba;
    uint32_t total_clusters;

    uint8_t *sec_buf;
} fat_fs_t;

fat_fs_t *fat_mount(block_device_t *dev);
void fat_unmount(fat_fs_t *fs);

int fat_read_file(fat_fs_t *fs, const char *path, void *buf, uint32_t max_size, uint32_t *out_size);
int fat_write_file(fat_fs_t *fs, const char *path, const void *data, uint32_t size);
int fat_delete_file(fat_fs_t *fs, const char *path);
typedef struct {
    char     name[13];      // name
    uint32_t size;          // size in bytes
    uint32_t first_cluster; // start cluster
    uint8_t  attr;          // READ_ONLY, HIDDEN, DIRECTORY, etc
    bool     is_dir;        // true if dir
} fat_dir_entry_t;

int fat_read_dir(fat_fs_t *fs, const char *path,
                 fat_dir_entry_t *out_entries, uint32_t max_entries, uint32_t *out_count);

int fat_get_file_size(fat_fs_t *fs, const char *path);
int fat_mkdir(fat_fs_t *fs, const char *path);
int fat_delete_dir(fat_fs_t *fs, const char *path);
int fat_stat(fat_fs_t *fs, const char *path, fat_dir_entry_t *out_entry);
int fat_count_free_clusters(fat_fs_t *fs, uint32_t *out_free);
