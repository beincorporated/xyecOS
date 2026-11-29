#include "fat.h"
#include "heap.h"
#include "string.h"
#include "screen.h"

#define FAT_ATTR_READ_ONLY 0x01
#define FAT_ATTR_HIDDEN    0x02
#define FAT_ATTR_SYSTEM    0x04
#define FAT_ATTR_VOLUME_ID 0x08
#define FAT_ATTR_DIRECTORY 0x10
#define FAT_ATTR_ARCHIVE   0x20
#define FAT_ATTR_LFN       0x0F

typedef struct __attribute__((packed)) {
    uint8_t  jmp[3];
    char     oem[8];
    uint16_t bytes_per_sector;
    uint8_t  sectors_per_cluster;
    uint16_t reserved_sectors;
    uint8_t  num_fats;
    uint16_t root_entry_count;
    uint16_t total_sectors_16;
    uint8_t  media_type;
    uint16_t fat_size_16;
    uint16_t sectors_per_track;
    uint16_t num_heads;
    uint32_t hidden_sectors;
    uint32_t total_sectors_32;
    union {
        struct __attribute__((packed)) {
            uint8_t  drive_number;
            uint8_t  reserved1;
            uint8_t  boot_sig;
            uint32_t volume_id;
            char     volume_label[11];
            char     fs_type[8];
        } fat16;
        struct __attribute__((packed)) {
            uint32_t fat_size_32;
            uint16_t ext_flags;
            uint16_t fs_version;
            uint32_t root_cluster;
            uint16_t fs_info;
            uint16_t backup_boot_sector;
            uint8_t  reserved[12];
            uint8_t  drive_number;
            uint8_t  reserved1;
            uint8_t  boot_sig;
            uint32_t volume_id;
            char     volume_label[11];
            char     fs_type[8];
        } fat32;
    } ext;
    uint8_t  boot_code[420];
    uint16_t boot_signature_55aa;
} fat_bpb_t;

typedef struct __attribute__((packed)) {
    char     name[11];
    uint8_t  attr;
    uint8_t  nt_res;
    uint8_t  crt_time_tenth;
    uint16_t crt_time;
    uint16_t crt_date;
    uint16_t lst_acc_date;
    uint16_t fst_clus_hi;
    uint16_t wrt_time;
    uint16_t wrt_date;
    uint16_t fst_clus_lo;
    uint32_t file_size;
} fat_dirent_t;

static uint32_t cluster_to_lba(fat_fs_t *fs, uint32_t cluster) {
    return fs->data_start_lba + (cluster - 2) * fs->sectors_per_cluster;
}

static uint32_t dirent_get_cluster(fat_fs_t *fs, const fat_dirent_t *de) {
    uint32_t clus = de->fst_clus_lo;
    if (fs->type == FAT_TYPE_32) {
        clus |= ((uint32_t)de->fst_clus_hi << 16);
    }
    return clus;
}

static void dirent_set_cluster(fat_fs_t *fs, fat_dirent_t *de, uint32_t clus) {
    de->fst_clus_lo = (uint16_t)(clus & 0xFFFF);
    de->fst_clus_hi = (fs->type == FAT_TYPE_32) ? (uint16_t)((clus >> 16) & 0xFFFF) : 0;
}

static bool is_eoc(fat_fs_t *fs, uint32_t clus) {
    if (fs->type == FAT_TYPE_12) return clus >= 0x0FF8;
    if (fs->type == FAT_TYPE_16) return clus >= 0xFFF8;
    return clus >= 0x0FFFFFF8;
}

static uint32_t eoc_value(fat_fs_t *fs) {
    if (fs->type == FAT_TYPE_12) return 0x0FFF;
    if (fs->type == FAT_TYPE_16) return 0xFFFF;
    return 0x0FFFFFFF;
}

static uint32_t fat_get_next_cluster(fat_fs_t *fs, uint32_t clus) {
    uint32_t fat_offset;
    if (fs->type == FAT_TYPE_12)      fat_offset = clus + (clus / 2);
    else if (fs->type == FAT_TYPE_16) fat_offset = clus * 2;
    else                              fat_offset = clus * 4;

    uint32_t fat_sec = fs->fat_start_lba + (fat_offset / fs->bytes_per_sector);
    uint32_t ent_off = fat_offset % fs->bytes_per_sector;

    if (blkdev_read(fs->dev, fat_sec, 1, fs->sec_buf) != 0) return eoc_value(fs);

    if (fs->type == FAT_TYPE_12) {
        uint16_t val;
        if (ent_off == fs->bytes_per_sector - 1) {
            uint8_t low = fs->sec_buf[ent_off];
            if (blkdev_read(fs->dev, fat_sec + 1, 1, fs->sec_buf) != 0) return eoc_value(fs);
            uint8_t high = fs->sec_buf[0];
            val = (uint16_t)low | ((uint16_t)high << 8);
        } else {
            val = *(uint16_t *)(fs->sec_buf + ent_off);
        }
        return (clus & 1) ? (val >> 4) : (val & 0x0FFF);
    }

    if (fs->type == FAT_TYPE_16) {
        return *(uint16_t *)(fs->sec_buf + ent_off);
    }

    return (*(uint32_t *)(fs->sec_buf + ent_off)) & 0x0FFFFFFF;
}

static int fat_set_cluster(fat_fs_t *fs, uint32_t clus, uint32_t val) {
    uint32_t fat_offset;
    if (fs->type == FAT_TYPE_12)      fat_offset = clus + (clus / 2);
    else if (fs->type == FAT_TYPE_16) fat_offset = clus * 2;
    else                              fat_offset = clus * 4;

    uint32_t sec_rel = fat_offset / fs->bytes_per_sector;
    uint32_t ent_off = fat_offset % fs->bytes_per_sector;

    for (uint32_t f = 0; f < fs->num_fats; f++) {
        uint32_t fat_sec = fs->fat_start_lba + (f * fs->fat_size_sectors) + sec_rel;
        if (blkdev_read(fs->dev, fat_sec, 1, fs->sec_buf) != 0) return -1;

        if (fs->type == FAT_TYPE_12) {
            if (ent_off == fs->bytes_per_sector - 1) {
                uint8_t b0 = fs->sec_buf[ent_off];
                if (clus & 1) {
                    fs->sec_buf[ent_off] = (b0 & 0x0F) | ((val & 0x0F) << 4);
                } else {
                    fs->sec_buf[ent_off] = (uint8_t)(val & 0xFF);
                }
                if (blkdev_write(fs->dev, fat_sec, 1, fs->sec_buf) != 0) return -1;

                if (blkdev_read(fs->dev, fat_sec + 1, 1, fs->sec_buf) != 0) return -1;
                uint8_t b1 = fs->sec_buf[0];
                if (clus & 1) {
                    fs->sec_buf[0] = (uint8_t)((val >> 4) & 0xFF);
                } else {
                    fs->sec_buf[0] = (b1 & 0xF0) | ((val >> 8) & 0x0F);
                }
                if (blkdev_write(fs->dev, fat_sec + 1, 1, fs->sec_buf) != 0) return -1;
                continue;
            } else {
                uint16_t old = *(uint16_t *)(fs->sec_buf + ent_off);
                if (clus & 1) {
                    *(uint16_t *)(fs->sec_buf + ent_off) = (old & 0x000F) | ((uint16_t)(val & 0x0FFF) << 4);
                } else {
                    *(uint16_t *)(fs->sec_buf + ent_off) = (old & 0xF000) | (uint16_t)(val & 0x0FFF);
                }
            }
        } else if (fs->type == FAT_TYPE_16) {
            *(uint16_t *)(fs->sec_buf + ent_off) = (uint16_t)(val & 0xFFFF);
        } else {
            uint32_t old = *(uint32_t *)(fs->sec_buf + ent_off);
            *(uint32_t *)(fs->sec_buf + ent_off) = (old & 0xF0000000) | (val & 0x0FFFFFFF);
        }

        if (blkdev_write(fs->dev, fat_sec, 1, fs->sec_buf) != 0) return -1;
    }
    return 0;
}

static void fat_free_chain(fat_fs_t *fs, uint32_t start_clus) {
    uint32_t curr = start_clus;
    while (curr >= 2 && !is_eoc(fs, curr)) {
        uint32_t next = fat_get_next_cluster(fs, curr);
        fat_set_cluster(fs, curr, 0);
        curr = next;
    }
}

static uint32_t fat_alloc_cluster(fat_fs_t *fs) {
    for (uint32_t c = 2; c < fs->total_clusters + 2; c++) {
        if (fat_get_next_cluster(fs, c) == 0) {
            if (fat_set_cluster(fs, c, eoc_value(fs)) != 0) return 0;
            memset(fs->sec_buf, 0, fs->bytes_per_sector);
            uint32_t lba = cluster_to_lba(fs, c);
            for (uint32_t s = 0; s < fs->sectors_per_cluster; s++) {
                blkdev_write(fs->dev, lba + s, 1, fs->sec_buf);
            }
            return c;
        }
    }
    return 0;
}

static void to_fat_name(const char *src, char out[11]) {
    memset(out, ' ', 11);
    if (strcmp(src, ".") == 0) {
        out[0] = '.';
        return;
    }
    if (strcmp(src, "..") == 0) {
        out[0] = '.';
        out[1] = '.';
        return;
    }
    int i = 0, j = 0;
    while (src[i] && src[i] != '.' && j < 8) {
        char c = src[i++];
        if (c >= 'a' && c <= 'z') c -= 32;
        out[j++] = c;
    }
    while (src[i] && src[i] != '.') i++;
    if (src[i] == '.') {
        i++;
        j = 8;
        while (src[i] && j < 11) {
            char c = src[i++];
            if (c >= 'a' && c <= 'z') c -= 32;
            out[j++] = c;
        }
    }
}

static bool str_eq_nocase(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'a' && ca <= 'z') ca -= 32;
        if (cb >= 'a' && cb <= 'z') cb -= 32;
        if (ca != cb) return false;
    }
    return *a == *b;
}

typedef struct {
    char name[128];
    bool valid;
} lfn_state_t;

static void lfn_consume(lfn_state_t *st, const uint8_t *raw) {
    uint8_t ord = raw[0];
    if (ord == 0xE5 || ord == 0x00) {
        st->valid = false;
        return;
    }
    if (ord & 0x40) {
        memset(st->name, 0, sizeof(st->name));
        st->valid = true;
    }
    if (!st->valid) return;

    int seq = (int)(ord & 0x1F) - 1;
    if (seq < 0 || seq * 13 >= (int)sizeof(st->name) - 1) {
        st->valid = false;
        return;
    }

    static const uint8_t offsets[13] = {
        1, 3, 5, 7, 9,
        14, 16, 18, 20, 22, 24,
        28, 30
    };
    int base = seq * 13;
    for (int i = 0; i < 13 && base + i < (int)sizeof(st->name) - 1; i++) {
        uint16_t ch = (uint16_t)raw[offsets[i]] | ((uint16_t)raw[offsets[i] + 1] << 8);
        if (ch == 0x0000 || ch == 0xFFFF) {
            st->name[base + i] = '\0';
            break;
        }
        st->name[base + i] = (ch < 0x80) ? (char)ch : '?';
    }
}

static int dir_find_entry_named(fat_fs_t *fs, uint32_t dir_clus, const char *orig_name,
                                const char fat_name[11], fat_dirent_t *out_de,
                                uint32_t *out_lba, uint32_t *out_off) {
    uint32_t entries_per_sec = fs->bytes_per_sector / sizeof(fat_dirent_t);
    lfn_state_t lfn;
    memset(&lfn, 0, sizeof(lfn));

    if (dir_clus == 0 && fs->type != FAT_TYPE_32) {
        for (uint32_t s = 0; s < fs->root_dir_sectors; s++) {
            uint32_t lba = fs->root_dir_start_lba + s;
            if (blkdev_read(fs->dev, lba, 1, fs->sec_buf) != 0) return -1;
            fat_dirent_t *entries = (fat_dirent_t *)fs->sec_buf;
            for (uint32_t e = 0; e < entries_per_sec; e++) {
                uint8_t first = (uint8_t)entries[e].name[0];
                if (first == 0x00) return -1;
                if (first == 0xE5) {
                    lfn.valid = false;
                    continue;
                }
                if ((entries[e].attr & FAT_ATTR_LFN) == FAT_ATTR_LFN) {
                    lfn_consume(&lfn, (const uint8_t *)&entries[e]);
                    continue;
                }
                bool match = (memcmp(entries[e].name, fat_name, 11) == 0) ||
                             (lfn.valid && orig_name && str_eq_nocase(lfn.name, orig_name));
                lfn.valid = false;
                if (match) {
                    if (out_de)  *out_de  = entries[e];
                    if (out_lba) *out_lba = lba;
                    if (out_off) *out_off = e * sizeof(fat_dirent_t);
                    return 0;
                }
            }
        }
        return -1;
    }

    uint32_t curr = (dir_clus == 0) ? fs->root_cluster : dir_clus;
    while (curr >= 2 && !is_eoc(fs, curr)) {
        uint32_t base_lba = cluster_to_lba(fs, curr);
        for (uint32_t s = 0; s < fs->sectors_per_cluster; s++) {
            uint32_t lba = base_lba + s;
            if (blkdev_read(fs->dev, lba, 1, fs->sec_buf) != 0) return -1;
            fat_dirent_t *entries = (fat_dirent_t *)fs->sec_buf;
            for (uint32_t e = 0; e < entries_per_sec; e++) {
                uint8_t first = (uint8_t)entries[e].name[0];
                if (first == 0x00) return -1;
                if (first == 0xE5) {
                    lfn.valid = false;
                    continue;
                }
                if ((entries[e].attr & FAT_ATTR_LFN) == FAT_ATTR_LFN) {
                    lfn_consume(&lfn, (const uint8_t *)&entries[e]);
                    continue;
                }
                bool match = (memcmp(entries[e].name, fat_name, 11) == 0) ||
                             (lfn.valid && orig_name && str_eq_nocase(lfn.name, orig_name));
                lfn.valid = false;
                if (match) {
                    if (out_de)  *out_de  = entries[e];
                    if (out_lba) *out_lba = lba;
                    if (out_off) *out_off = e * sizeof(fat_dirent_t);
                    return 0;
                }
            }
        }
        curr = fat_get_next_cluster(fs, curr);
    }
    return -1;
}

static int dir_alloc_slot(fat_fs_t *fs, uint32_t dir_clus, uint32_t *out_lba, uint32_t *out_off) {
    uint32_t entries_per_sec = fs->bytes_per_sector / sizeof(fat_dirent_t);

    if (dir_clus == 0 && fs->type != FAT_TYPE_32) {
        for (uint32_t s = 0; s < fs->root_dir_sectors; s++) {
            uint32_t lba = fs->root_dir_start_lba + s;
            if (blkdev_read(fs->dev, lba, 1, fs->sec_buf) != 0) return -1;
            fat_dirent_t *entries = (fat_dirent_t *)fs->sec_buf;
            for (uint32_t e = 0; e < entries_per_sec; e++) {
                uint8_t first = (uint8_t)entries[e].name[0];
                if (first == 0x00 || first == 0xE5) {
                    *out_lba = lba;
                    *out_off = e * sizeof(fat_dirent_t);
                    return 0;
                }
            }
        }
        return -1;
    }

    uint32_t curr = (dir_clus == 0) ? fs->root_cluster : dir_clus;
    uint32_t prev = 0;
    while (curr >= 2 && !is_eoc(fs, curr)) {
        uint32_t base_lba = cluster_to_lba(fs, curr);
        for (uint32_t s = 0; s < fs->sectors_per_cluster; s++) {
            uint32_t lba = base_lba + s;
            if (blkdev_read(fs->dev, lba, 1, fs->sec_buf) != 0) return -1;
            fat_dirent_t *entries = (fat_dirent_t *)fs->sec_buf;
            for (uint32_t e = 0; e < entries_per_sec; e++) {
                uint8_t first = (uint8_t)entries[e].name[0];
                if (first == 0x00 || first == 0xE5) {
                    *out_lba = lba;
                    *out_off = e * sizeof(fat_dirent_t);
                    return 0;
                }
            }
        }
        prev = curr;
        curr = fat_get_next_cluster(fs, curr);
    }

    uint32_t new_clus = fat_alloc_cluster(fs);
    if (!new_clus) return -1;
    if (prev >= 2) fat_set_cluster(fs, prev, new_clus);

    *out_lba = cluster_to_lba(fs, new_clus);
    *out_off = 0;
    return 0;
}

static int resolve_path_ex(fat_fs_t *fs, const char *path, uint32_t *out_parent_clus,
                           char out_leaf_fat[11], char *out_leaf_orig, size_t orig_cap) {
    if (!path) return -1;
    while (*path == '/') path++;

    uint32_t curr_dir = (fs->type == FAT_TYPE_32) ? fs->root_cluster : 0;
    if (*path == '\0') {
        *out_parent_clus = curr_dir;
        if (out_leaf_fat) out_leaf_fat[0] = '\0';
        if (out_leaf_orig && orig_cap > 0) out_leaf_orig[0] = '\0';
        return 0;
    }

    char segment[64];
    while (*path) {
        int len = 0;
        while (*path && *path != '/' && len < 63) {
            segment[len++] = *path++;
        }
        segment[len] = '\0';
        while (*path == '/') path++;

        char fat_name[11];
        to_fat_name(segment, fat_name);

        if (*path == '\0') {
            *out_parent_clus = curr_dir;
            if (out_leaf_fat) memcpy(out_leaf_fat, fat_name, 11);
            if (out_leaf_orig && orig_cap > 0) {
                strncpy(out_leaf_orig, segment, orig_cap - 1);
                out_leaf_orig[orig_cap - 1] = '\0';
            }
            return 0;
        }

        fat_dirent_t de;
        if (dir_find_entry_named(fs, curr_dir, segment, fat_name, &de, NULL, NULL) != 0) return -1;
        if (!(de.attr & FAT_ATTR_DIRECTORY)) return -1;
        curr_dir = dirent_get_cluster(fs, &de);
    }
    return -1;
}

fat_fs_t *fat_mount(block_device_t *dev) {
    if (!dev || dev->sector_size < 512) return NULL;

    uint8_t *sec = (uint8_t *)kmalloc(dev->sector_size);
    if (!sec) return NULL;

    if (blkdev_read(dev, 0, 1, sec) != 0) {
        kfree(sec);
        return NULL;
    }

    fat_bpb_t *bpb = (fat_bpb_t *)sec;
    if (bpb->bytes_per_sector == 0 || bpb->sectors_per_cluster == 0 || bpb->num_fats == 0) {
        kfree(sec);
        printf("fat: неверная разметка! (bytes per sector/sectors per cluster/num fats равен 0)\n");
        return NULL;
    }

    if (bpb->boot_signature_55aa != 0xAA55) {
        printf("fat: неверная разметка! (сигнатура 0x55aa не обнаружена)\n");
        return NULL;
    }
    
    uint16_t bps = bpb->bytes_per_sector;
    if (bps != 512 && bps != 1024 && bps != 2048 && bps != 4096) {
        printf("fat: неверная разметка! (bytes per sector не кратен 512 либо слишком большой)\n");
        return NULL;
    }
    
    uint8_t spc = bpb->sectors_per_cluster;
    if (spc == 0 || (spc & (spc - 1)) != 0) {
        printf("fat: неверная разметка! (sectors per cluster не кратен 2 либо равен 0)\n");
        return NULL;
    }
    
    if (bpb->reserved_sectors == 0 || bpb->num_fats == 0 || bpb->num_fats > 4) {
        printf("fat: неверная разметка! (нет зарезервированной области либо неккоректное количество копий FAT)\n");
        return NULL;
    }
    
    uint32_t total_sectors = bpb->total_sectors_16 ? bpb->total_sectors_16 : bpb->total_sectors_32;
    if (total_sectors == 0 || total_sectors > dev->total_sectors) {
        printf("fat: неверная разметка! (количество секторов равно нулю либо превышает количество секторов устройства)\n");
        return NULL;
    }

    fat_fs_t *fs = (fat_fs_t *)kmalloc(sizeof(fat_fs_t));
    if (!fs) {
        kfree(sec);
        return NULL;
    }
    memset(fs, 0, sizeof(fat_fs_t));

    fs->dev                 = dev;
    fs->bytes_per_sector    = bpb->bytes_per_sector;
    fs->sectors_per_cluster = bpb->sectors_per_cluster;
    fs->cluster_size        = fs->bytes_per_sector * fs->sectors_per_cluster;
    fs->num_fats            = bpb->num_fats;
    fs->fat_start_lba       = bpb->reserved_sectors;

    fs->fat_size_sectors = (bpb->fat_size_16 != 0) ? bpb->fat_size_16 : bpb->ext.fat32.fat_size_32;

    fs->root_dir_sectors = ((bpb->root_entry_count * 32) + (fs->bytes_per_sector - 1)) / fs->bytes_per_sector;
    fs->root_dir_start_lba = fs->fat_start_lba + (fs->num_fats * fs->fat_size_sectors);
    fs->data_start_lba = fs->root_dir_start_lba + fs->root_dir_sectors;

    uint32_t data_sectors = total_sectors - fs->data_start_lba;
    fs->total_clusters = data_sectors / fs->sectors_per_cluster;

    if (fs->total_clusters < 4085) {
        fs->type = FAT_TYPE_12;
    } else if (fs->total_clusters < 65525) {
        fs->type = FAT_TYPE_16;
    } else {
        fs->type = FAT_TYPE_32;
        fs->root_cluster = bpb->ext.fat32.root_cluster;
    }

    fs->sec_buf = sec;
    printf("fat: смонтирован '%s' (FAT%d, кластер %u Б, кластеров: %u)\n",
           dev->name, fs->type, fs->cluster_size, fs->total_clusters);
    return fs;
}

void fat_unmount(fat_fs_t *fs) {
    if (!fs) return;
    if (fs->sec_buf) kfree(fs->sec_buf);
    kfree(fs);
}

int fat_read_file(fat_fs_t *fs, const char *path, void *buf, uint32_t max_size, uint32_t *out_size) {
    if (!fs || !path || !buf) return -1;

    uint32_t parent_clus;
    char fat_name[11];
    char orig_name[64];
    if (resolve_path_ex(fs, path, &parent_clus, fat_name, orig_name, sizeof(orig_name)) != 0 || fat_name[0] == '\0') return -1;

    fat_dirent_t de;
    if (dir_find_entry_named(fs, parent_clus, orig_name, fat_name, &de, NULL, NULL) != 0) return -2;
    if (de.attr & FAT_ATTR_DIRECTORY) return -3;

    uint32_t to_read = (de.file_size < max_size) ? de.file_size : max_size;
    uint32_t read_done = 0;
    uint32_t clus = dirent_get_cluster(fs, &de);
    uint8_t *dst = (uint8_t *)buf;

    while (read_done < to_read && clus >= 2 && !is_eoc(fs, clus)) {
        uint32_t lba = cluster_to_lba(fs, clus);
        for (uint32_t s = 0; s < fs->sectors_per_cluster && read_done < to_read; s++) {
            if (blkdev_read(fs->dev, lba + s, 1, fs->sec_buf) != 0) return -4;
            uint32_t chunk = to_read - read_done;
            if (chunk > fs->bytes_per_sector) chunk = fs->bytes_per_sector;
            memcpy(dst + read_done, fs->sec_buf, chunk);
            read_done += chunk;
        }
        clus = fat_get_next_cluster(fs, clus);
    }

    if (out_size) *out_size = read_done;
    return 0;
}

int fat_write_file(fat_fs_t *fs, const char *path, const void *data, uint32_t size) {
    if (!fs || !path || (!data && size > 0)) return -1;
    if (fs->dev->read_only) return -2;

    uint32_t parent_clus;
    char fat_name[11];
    char orig_name[64];
    if (resolve_path_ex(fs, path, &parent_clus, fat_name, orig_name, sizeof(orig_name)) != 0 || fat_name[0] == '\0') return -1;

    fat_dirent_t de;
    uint32_t de_lba = 0, de_off = 0;
    bool exists = (dir_find_entry_named(fs, parent_clus, orig_name, fat_name, &de, &de_lba, &de_off) == 0);

    if (exists) {
        if (de.attr & FAT_ATTR_DIRECTORY) return -3;
        uint32_t old_clus = dirent_get_cluster(fs, &de);
        if (old_clus >= 2) fat_free_chain(fs, old_clus);
    } else {
        if (dir_alloc_slot(fs, parent_clus, &de_lba, &de_off) != 0) return -4;
        memset(&de, 0, sizeof(fat_dirent_t));
        memcpy(de.name, fat_name, 11);
        de.attr = FAT_ATTR_ARCHIVE;
    }

    uint32_t first_clus = 0;
    uint32_t prev_clus = 0;
    uint32_t written = 0;
    const uint8_t *src = (const uint8_t *)data;

    while (written < size) {
        uint32_t clus = fat_alloc_cluster(fs);
        if (!clus) {
            if (first_clus >= 2) fat_free_chain(fs, first_clus);
            return -5;
        }
        if (first_clus == 0) first_clus = clus;
        if (prev_clus != 0) fat_set_cluster(fs, prev_clus, clus);
        prev_clus = clus;

        uint32_t lba = cluster_to_lba(fs, clus);
        for (uint32_t s = 0; s < fs->sectors_per_cluster && written < size; s++) {
            uint32_t chunk = size - written;
            if (chunk > fs->bytes_per_sector) chunk = fs->bytes_per_sector;
            memset(fs->sec_buf, 0, fs->bytes_per_sector);
            memcpy(fs->sec_buf, src + written, chunk);
            if (blkdev_write(fs->dev, lba + s, 1, fs->sec_buf) != 0) return -6;
            written += chunk;
        }
    }

    dirent_set_cluster(fs, &de, first_clus);
    de.file_size = size;

    if (blkdev_read(fs->dev, de_lba, 1, fs->sec_buf) != 0) return -6;
    memcpy(fs->sec_buf + de_off, &de, sizeof(fat_dirent_t));
    if (blkdev_write(fs->dev, de_lba, 1, fs->sec_buf) != 0) return -6;

    return 0;
}

int fat_delete_file(fat_fs_t *fs, const char *path) {
    if (!fs || !path || fs->dev->read_only) return -1;

    uint32_t parent_clus;
    char fat_name[11];
    char orig_name[64];
    if (resolve_path_ex(fs, path, &parent_clus, fat_name, orig_name, sizeof(orig_name)) != 0 || fat_name[0] == '\0') return -1;

    fat_dirent_t de;
    uint32_t de_lba = 0, de_off = 0;
    if (dir_find_entry_named(fs, parent_clus, orig_name, fat_name, &de, &de_lba, &de_off) != 0) return -2;
    if (de.attr & FAT_ATTR_DIRECTORY) return -3;

    uint32_t start_clus = dirent_get_cluster(fs, &de);
    if (start_clus >= 2) fat_free_chain(fs, start_clus);

    if (blkdev_read(fs->dev, de_lba, 1, fs->sec_buf) != 0) return -4;
    fs->sec_buf[de_off] = 0xE5;
    if (blkdev_write(fs->dev, de_lba, 1, fs->sec_buf) != 0) return -4;

    return 0;
}

static void from_fat_name(const char raw[11], char out[13]) {
    int pos = 0;

    int name_end = 7;
    while (name_end >= 0 && raw[name_end] == ' ') name_end--;
    for (int i = 0; i <= name_end; i++) {
        out[pos++] = raw[i];
    }

    int ext_end = 10;
    while (ext_end >= 8 && raw[ext_end] == ' ') ext_end--;
    if (ext_end >= 8) {
        out[pos++] = '.';
        for (int i = 8; i <= ext_end; i++) {
            out[pos++] = raw[i];
        }
    }

    out[pos] = '\0';
}

static void fill_dir_entry(fat_fs_t *fs, const fat_dirent_t *raw, fat_dir_entry_t *out) {
    from_fat_name(raw->name, out->name);
    out->size          = raw->file_size;
    out->first_cluster = dirent_get_cluster(fs, raw);
    out->attr          = raw->attr;
    out->is_dir        = (raw->attr & FAT_ATTR_DIRECTORY) != 0;
}

int fat_read_dir(fat_fs_t *fs, const char *path,
                 fat_dir_entry_t *out_entries, uint32_t max_entries, uint32_t *out_count) {
    if (!fs || !out_entries || max_entries == 0) return -1;

    uint32_t target_clus = (fs->type == FAT_TYPE_32) ? fs->root_cluster : 0;
    if (path && path[0] != '\0' && !(path[0] == '/' && path[1] == '\0')) {
        uint32_t parent_clus;
        char fat_name[11];
        char orig_name[64];
        if (resolve_path_ex(fs, path, &parent_clus, fat_name, orig_name, sizeof(orig_name)) != 0) return -1;

        fat_dirent_t de;
        if (dir_find_entry_named(fs, parent_clus, orig_name, fat_name, &de, NULL, NULL) != 0) return -2;
        if (!(de.attr & FAT_ATTR_DIRECTORY)) return -3;
        target_clus = dirent_get_cluster(fs, &de);
    }

    uint32_t entries_per_sec = fs->bytes_per_sector / sizeof(fat_dirent_t);
    uint32_t count = 0;

    if (target_clus == 0 && fs->type != FAT_TYPE_32) {
        for (uint32_t s = 0; s < fs->root_dir_sectors && count < max_entries; s++) {
            if (blkdev_read(fs->dev, fs->root_dir_start_lba + s, 1, fs->sec_buf) != 0) return -4;
            fat_dirent_t *entries = (fat_dirent_t *)fs->sec_buf;

            for (uint32_t e = 0; e < entries_per_sec && count < max_entries; e++) {
                uint8_t first = (uint8_t)entries[e].name[0];
                if (first == 0x00) goto done;
                if (first == 0xE5 || (entries[e].attr & FAT_ATTR_LFN) == FAT_ATTR_LFN) continue;
                if (entries[e].attr & FAT_ATTR_VOLUME_ID) continue;

                fill_dir_entry(fs, &entries[e], &out_entries[count++]);
            }
        }
        goto done;
    }

    uint32_t curr = target_clus;
    while (curr >= 2 && !is_eoc(fs, curr) && count < max_entries) {
        uint32_t base_lba = cluster_to_lba(fs, curr);
        for (uint32_t s = 0; s < fs->sectors_per_cluster && count < max_entries; s++) {
            if (blkdev_read(fs->dev, base_lba + s, 1, fs->sec_buf) != 0) return -4;
            fat_dirent_t *entries = (fat_dirent_t *)fs->sec_buf;

            for (uint32_t e = 0; e < entries_per_sec && count < max_entries; e++) {
                uint8_t first = (uint8_t)entries[e].name[0];
                if (first == 0x00) goto done;
                if (first == 0xE5 || (entries[e].attr & FAT_ATTR_LFN) == FAT_ATTR_LFN) continue;
                if (entries[e].attr & FAT_ATTR_VOLUME_ID) continue;

                fill_dir_entry(fs, &entries[e], &out_entries[count++]);
            }
        }
        curr = fat_get_next_cluster(fs, curr);
    }

done:
    if (out_count) *out_count = count;
    return 0;
}

int fat_get_file_size(fat_fs_t *fs, const char *path) {
    if (!fs || !path) return -1;

    uint32_t parent_clus;
    char fat_name[11];
    char orig_name[64];
    if (resolve_path_ex(fs, path, &parent_clus, fat_name, orig_name, sizeof(orig_name)) != 0 || fat_name[0] == '\0') return -1;

    fat_dirent_t de;
    if (dir_find_entry_named(fs, parent_clus, orig_name, fat_name, &de, NULL, NULL) != 0) return -2;
    if (de.attr & FAT_ATTR_DIRECTORY) return -3;
    if (de.file_size > 0x7FFFFFFF) return -4;

    return (int)de.file_size;
}

int fat_mkdir(fat_fs_t *fs, const char *path) {
    if (!fs || !path || fs->dev->read_only) return -1;

    uint32_t parent_clus;
    char fat_name[11];
    char orig_name[64];
    if (resolve_path_ex(fs, path, &parent_clus, fat_name, orig_name, sizeof(orig_name)) != 0 || fat_name[0] == '\0') return -1;

    if (dir_find_entry_named(fs, parent_clus, orig_name, fat_name, NULL, NULL, NULL) == 0) return -2;

    uint32_t de_lba = 0, de_off = 0;
    if (dir_alloc_slot(fs, parent_clus, &de_lba, &de_off) != 0) return -3;

    uint32_t new_clus = fat_alloc_cluster(fs);
    if (!new_clus) return -4;

    /* Initialize '.' and '..' entries in the first sector of the new cluster */
    memset(fs->sec_buf, 0, fs->bytes_per_sector);
    fat_dirent_t *dot = (fat_dirent_t *)fs->sec_buf;

    memset(dot[0].name, ' ', 11);
    dot[0].name[0] = '.';
    dot[0].attr = FAT_ATTR_DIRECTORY;
    dirent_set_cluster(fs, &dot[0], new_clus);

    uint32_t dotdot_clus = parent_clus;
    if (fs->type == FAT_TYPE_32 && parent_clus == fs->root_cluster) {
        dotdot_clus = 0;
    }
    memset(dot[1].name, ' ', 11);
    dot[1].name[0] = '.';
    dot[1].name[1] = '.';
    dot[1].attr = FAT_ATTR_DIRECTORY;
    dirent_set_cluster(fs, &dot[1], dotdot_clus);

    if (blkdev_write(fs->dev, cluster_to_lba(fs, new_clus), 1, fs->sec_buf) != 0) {
        fat_free_chain(fs, new_clus);
        return -5;
    }

    fat_dirent_t de;
    memset(&de, 0, sizeof(fat_dirent_t));
    memcpy(de.name, fat_name, 11);
    de.attr = FAT_ATTR_DIRECTORY;
    dirent_set_cluster(fs, &de, new_clus);
    de.file_size = 0;

    if (blkdev_read(fs->dev, de_lba, 1, fs->sec_buf) != 0) return -5;
    memcpy(fs->sec_buf + de_off, &de, sizeof(fat_dirent_t));
    if (blkdev_write(fs->dev, de_lba, 1, fs->sec_buf) != 0) return -5;

    return 0;
}

static bool dir_is_empty(fat_fs_t *fs, uint32_t dir_clus) {
    uint32_t entries_per_sec = fs->bytes_per_sector / sizeof(fat_dirent_t);
    uint32_t curr = dir_clus;

    while (curr >= 2 && !is_eoc(fs, curr)) {
        uint32_t base_lba = cluster_to_lba(fs, curr);
        for (uint32_t s = 0; s < fs->sectors_per_cluster; s++) {
            if (blkdev_read(fs->dev, base_lba + s, 1, fs->sec_buf) != 0) return false;
            fat_dirent_t *entries = (fat_dirent_t *)fs->sec_buf;
            for (uint32_t e = 0; e < entries_per_sec; e++) {
                uint8_t first = (uint8_t)entries[e].name[0];
                if (first == 0x00) return true;
                if (first == 0xE5 || (entries[e].attr & FAT_ATTR_LFN) == FAT_ATTR_LFN) continue;
                if (entries[e].attr & FAT_ATTR_VOLUME_ID) continue;
                if (memcmp(entries[e].name, ".          ", 11) == 0 ||
                    memcmp(entries[e].name, "..         ", 11) == 0) {
                    continue;
                }
                return false;
            }
        }
        curr = fat_get_next_cluster(fs, curr);
    }
    return true;
}

int fat_delete_dir(fat_fs_t *fs, const char *path) {
    if (!fs || !path || fs->dev->read_only) return -1;

    uint32_t parent_clus;
    char fat_name[11];
    char orig_name[64];
    if (resolve_path_ex(fs, path, &parent_clus, fat_name, orig_name, sizeof(orig_name)) != 0 || fat_name[0] == '\0') return -1;
    if (memcmp(fat_name, ".          ", 11) == 0 || memcmp(fat_name, "..         ", 11) == 0) return -1;

    fat_dirent_t de;
    uint32_t de_lba = 0, de_off = 0;
    if (dir_find_entry_named(fs, parent_clus, orig_name, fat_name, &de, &de_lba, &de_off) != 0) return -2;
    if (!(de.attr & FAT_ATTR_DIRECTORY)) return -3;

    uint32_t start_clus = dirent_get_cluster(fs, &de);
    if (start_clus >= 2 && !dir_is_empty(fs, start_clus)) return -4;

    if (start_clus >= 2) fat_free_chain(fs, start_clus);

    if (blkdev_read(fs->dev, de_lba, 1, fs->sec_buf) != 0) return -5;
    fs->sec_buf[de_off] = 0xE5;
    if (blkdev_write(fs->dev, de_lba, 1, fs->sec_buf) != 0) return -5;

    return 0;
}

int fat_stat(fat_fs_t *fs, const char *path, fat_dir_entry_t *out_entry) {
    if (!fs || !path || !out_entry) return -1;

    uint32_t parent_clus;
    char fat_name[11];
    char orig_name[64];
    if (resolve_path_ex(fs, path, &parent_clus, fat_name, orig_name, sizeof(orig_name)) != 0) return -1;

    if (fat_name[0] == '\0') {
        memset(out_entry, 0, sizeof(*out_entry));
        out_entry->name[0] = '/';
        out_entry->name[1] = '\0';
        out_entry->first_cluster = (fs->type == FAT_TYPE_32) ? fs->root_cluster : 0;
        out_entry->attr = FAT_ATTR_DIRECTORY;
        out_entry->is_dir = true;
        return 0;
    }

    fat_dirent_t de;
    if (dir_find_entry_named(fs, parent_clus, orig_name, fat_name, &de, NULL, NULL) != 0) return -2;

    fill_dir_entry(fs, &de, out_entry);
    return 0;
}

int fat_count_free_clusters(fat_fs_t *fs, uint32_t *out_free) {
    if (!fs || !out_free) return -1;

    uint32_t free_cnt = 0;
    uint32_t cached_sec = 0xFFFFFFFFu;

    for (uint32_t c = 2; c < fs->total_clusters + 2; c++) {
        uint32_t fat_offset;
        if (fs->type == FAT_TYPE_12)      fat_offset = c + (c / 2);
        else if (fs->type == FAT_TYPE_16) fat_offset = c * 2;
        else                              fat_offset = c * 4;

        uint32_t fat_sec = fs->fat_start_lba + (fat_offset / fs->bytes_per_sector);
        uint32_t ent_off = fat_offset % fs->bytes_per_sector;

        if (fat_sec != cached_sec) {
            if (blkdev_read(fs->dev, fat_sec, 1, fs->sec_buf) != 0) return -2;
            cached_sec = fat_sec;
        }

        uint32_t val;
        if (fs->type == FAT_TYPE_12) {
            uint16_t raw;
            if (ent_off == fs->bytes_per_sector - 1) {
                uint8_t low = fs->sec_buf[ent_off];
                if (blkdev_read(fs->dev, fat_sec + 1, 1, fs->sec_buf) != 0) return -2;
                cached_sec = fat_sec + 1;
                uint8_t high = fs->sec_buf[0];
                raw = (uint16_t)low | ((uint16_t)high << 8);
            } else {
                raw = *(uint16_t *)(fs->sec_buf + ent_off);
            }
            val = (c & 1) ? (raw >> 4) : (raw & 0x0FFF);
        } else if (fs->type == FAT_TYPE_16) {
            val = *(uint16_t *)(fs->sec_buf + ent_off);
        } else {
            val = (*(uint32_t *)(fs->sec_buf + ent_off)) & 0x0FFFFFFF;
        }

        if (val == 0) free_cnt++;
    }

    *out_free = free_cnt;
    return 0;
}
