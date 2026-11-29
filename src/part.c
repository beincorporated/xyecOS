#include "part.h"
#include "drivelayer.h"
#include "heap.h"
#include "string.h"
#include "screen.h"

/* Контекст виртуального устройства раздела */
typedef struct {
    block_device_t *parent;
    uint64_t start_lba;
    uint64_t num_sectors;
} part_device_priv_t;

/* Структуры MBR */
typedef struct __attribute__((packed)) {
    uint8_t  boot_indicator;
    uint8_t  start_chs[3];
    uint8_t  part_type;
    uint8_t  end_chs[3];
    uint32_t start_lba;
    uint32_t sector_count;
} mbr_entry_t;

typedef struct __attribute__((packed)) {
    uint8_t     bootstrap[446];
    mbr_entry_t entries[4];
    uint16_t    signature;
} mbr_sector_t;

/* Структуры GPT */
typedef struct __attribute__((packed)) {
    uint8_t  signature[8];    /* "EFI PART" */
    uint32_t revision;
    uint32_t header_size;
    uint32_t header_crc32;
    uint32_t reserved;
    uint64_t current_lba;
    uint64_t backup_lba;
    uint64_t first_usable_lba;
    uint64_t last_usable_lba;
    uint8_t  disk_guid[16];
    uint64_t partition_entries_lba;
    uint32_t num_partition_entries;
    uint32_t sizeof_partition_entry;
    uint32_t partition_entries_crc32;
} gpt_header_t;

typedef struct __attribute__((packed)) {
    uint8_t  type_guid[16];
    uint8_t  unique_partition_guid[16];
    uint64_t starting_lba;
    uint64_t ending_lba;
    uint64_t attributes;
    uint16_t partition_name[36]; /* UTF-16LE */
} gpt_entry_t;

/* Операции виртуального блочного устройства раздела */
static int part_read(block_device_t *dev, uint64_t lba, uint32_t count, void *buf) {
    if (!dev || !dev->priv) return -1;
    part_device_priv_t *priv = (part_device_priv_t *)dev->priv;

    if (lba + count > priv->num_sectors) return -2;
    return blkdev_read(priv->parent, priv->start_lba + lba, count, buf);
}

static int part_write(block_device_t *dev, uint64_t lba, uint32_t count, const void *buf) {
    if (!dev || !dev->priv) return -1;
    part_device_priv_t *priv = (part_device_priv_t *)dev->priv;

    if (lba + count > priv->num_sectors) return -2;
    return blkdev_write(priv->parent, priv->start_lba + lba, count, buf);
}

static int part_flush(block_device_t *dev) {
    if (!dev || !dev->priv) return -1;
    part_device_priv_t *priv = (part_device_priv_t *)dev->priv;

    if (priv->parent && priv->parent->ops && priv->parent->ops->flush) {
        return priv->parent->ops->flush(priv->parent);
    }
    return 0;
}

static const block_ops_t part_ops = {
    .read  = part_read,
    .write = part_write,
    .flush = part_flush
};

/* Формирование имени: если имя диска оканчивается цифрой, разделяем 'p' (nvme0n1 -> nvme0n1p1, sda -> sda1) */
static void make_partition_name(char *out, size_t max_len, const char *parent_name, int part_num) {
    size_t plen = strlen(parent_name);
    bool ends_with_digit = false;
    if (plen > 0 && parent_name[plen - 1] >= '0' && parent_name[plen - 1] <= '9') {
        ends_with_digit = true;
    }

    size_t idx = 0;
    while (idx < plen && idx + 1 < max_len) {
        out[idx] = parent_name[idx];
        idx++;
    }

    if (ends_with_digit && idx + 1 < max_len) {
        out[idx++] = 'p';
    }

    /* Преобразование числа в строку */
    char num_str[16];
    int npos = 0;
    int temp = part_num;
    if (temp == 0) {
        num_str[npos++] = '0';
    } else {
        while (temp > 0 && npos < 15) {
            num_str[npos++] = (char)('0' + (temp % 10));
            temp /= 10;
        }
    }
    for (int i = npos - 1; i >= 0 && idx + 1 < max_len; i--) {
        out[idx++] = num_str[i];
    }
    out[idx] = '\0';
}

static void register_partition(block_device_t *parent, uint64_t start_lba, uint64_t num_sectors, int part_num) {
    if (num_sectors == 0 || start_lba + num_sectors > parent->total_sectors) {
        return;
    }

    part_device_priv_t *priv = (part_device_priv_t *)kmalloc(sizeof(part_device_priv_t));
    if (!priv) return;

    priv->parent = parent;
    priv->start_lba = start_lba;
    priv->num_sectors = num_sectors;

    block_device_t *vdev = (block_device_t *)kmalloc(sizeof(block_device_t));
    if (!vdev) {
        kfree(priv);
        return;
    }

    memset(vdev, 0, sizeof(block_device_t));
    make_partition_name(vdev->name, sizeof(vdev->name), parent->name, part_num);
    vdev->sector_size = parent->sector_size;
    vdev->total_sectors = num_sectors;
    vdev->read_only = parent->read_only;
    vdev->ops = &part_ops;
    vdev->priv = priv;
    vdev->next = NULL;

    drivelayer_register(vdev);
}

/* Проверка защитного MBR (Protective MBR) для GPT */
static bool is_protective_mbr(const mbr_sector_t *mbr) {
    if (mbr->signature != 0xAA55) return false;
    for (int i = 0; i < 4; i++) {
        if (mbr->entries[i].part_type == 0xEE) {
            return true;
        }
    }
    return false;
}

/* Поиск и регистрация разделов GPT */
static bool probe_gpt(block_device_t *dev) {
    if (dev->sector_size < 512 || dev->total_sectors < 34) {
        return false;
    }

    uint8_t *buf = (uint8_t *)kmalloc(dev->sector_size);
    if (!buf) return false;

    /* Считываем LBA 1 (GPT Header) */
    if (blkdev_read(dev, 1, 1, buf) != 0) {
        kfree(buf);
        return false;
    }

    gpt_header_t *gpt = (gpt_header_t *)buf;
    if (memcmp(gpt->signature, "EFI PART", 8) != 0) {
        kfree(buf);
        return false;
    }

    uint64_t entry_lba = gpt->partition_entries_lba;
    uint32_t num_entries = gpt->num_partition_entries;
    uint32_t entry_size = gpt->sizeof_partition_entry;

    kfree(buf);

    if (entry_size < sizeof(gpt_entry_t) || num_entries == 0) {
        return false;
    }

    uint32_t entries_per_sector = dev->sector_size / entry_size;
    if (entries_per_sector == 0) return false;

    uint32_t total_entry_sectors = (num_entries + entries_per_sector - 1) / entries_per_sector;

    uint8_t *sec_buf = (uint8_t *)kmalloc(dev->sector_size);
    if (!sec_buf) return false;

    uint32_t entry_count_read = 0;
    int part_num = 1;

    for (uint32_t s = 0; s < total_entry_sectors && entry_count_read < num_entries; s++) {
        if (blkdev_read(dev, entry_lba + s, 1, sec_buf) != 0) {
            break;
        }

        for (uint32_t i = 0; i < entries_per_sector && entry_count_read < num_entries; i++, entry_count_read++) {
            gpt_entry_t *entry = (gpt_entry_t *)(sec_buf + i * entry_size);

            /* Проверка нулевого GUID типа */
            bool is_empty = true;
            for (int b = 0; b < 16; b++) {
                if (entry->type_guid[b] != 0) {
                    is_empty = false;
                    break;
                }
            }

            if (!is_empty && entry->starting_lba <= entry->ending_lba) {
                uint64_t count = (entry->ending_lba - entry->starting_lba) + 1;
                register_partition(dev, entry->starting_lba, count, part_num);
            }
            part_num++;
        }
    }

    kfree(sec_buf);
    return true;
}

/* Проверка и парсинг MBR (включая расширенные разделы EBR) */
static void probe_ebr(block_device_t *dev, uint64_t ext_base_lba, uint64_t cur_ebr_lba, int *part_num) {
    uint8_t *buf = (uint8_t *)kmalloc(dev->sector_size);
    if (!buf) return;

    uint64_t current = cur_ebr_lba;
    int depth = 0;

    while (depth < 64) { /* Защита от бесконечных циклов в EBR */
        if (blkdev_read(dev, current, 1, buf) != 0) break;

        mbr_sector_t *ebr = (mbr_sector_t *)buf;
        if (ebr->signature != 0xAA55) break;

        /* Первая запись EBR - логический раздел (смещение от текущего EBR) */
        if (ebr->entries[0].part_type != 0 && ebr->entries[0].sector_count > 0) {
            uint64_t start = current + ebr->entries[0].start_lba;
            uint64_t count = ebr->entries[0].sector_count;
            register_partition(dev, start, count, *part_num);
            (*part_num)++;
        }

        /* Вторая запись EBR - указатель на следующий EBR (смещение от начала расширенного раздела) */
        if (ebr->entries[1].part_type == 0x05 || ebr->entries[1].part_type == 0x0F) {
            if (ebr->entries[1].sector_count == 0) break;
            current = ext_base_lba + ebr->entries[1].start_lba;
            depth++;
        } else {
            break;
        }
    }

    kfree(buf);
}

static bool probe_mbr(block_device_t *dev) {
    if (dev->sector_size < 512 || dev->total_sectors < 1) {
        return false;
    }

    uint8_t *buf = (uint8_t *)kmalloc(dev->sector_size);
    if (!buf) return false;

    if (blkdev_read(dev, 0, 1, buf) != 0) {
        kfree(buf);
        return false;
    }

    mbr_sector_t *mbr = (mbr_sector_t *)buf;
    if (mbr->signature != 0xAA55) {
        kfree(buf);
        return false;
    }

    /* Сохраняем записи MBR локально перед парсингом EBR */
    mbr_entry_t entries[4];
    memcpy(entries, mbr->entries, sizeof(entries));
    kfree(buf);

    int logical_part_num = 5;

    for (int i = 0; i < 4; i++) {
        uint8_t type = entries[i].part_type;
        if (type == 0x00 || entries[i].sector_count == 0) {
            continue;
        }

        if (type == 0x05 || type == 0x0F) {
            /* Расширенный раздел (Extended Partition) */
            uint64_t ext_base = entries[i].start_lba;
            probe_ebr(dev, ext_base, ext_base, &logical_part_num);
        } else {
            /* Основной раздел */
            register_partition(dev, entries[i].start_lba, entries[i].sector_count, i + 1);
        }
    }

    return true;
}

static void probe_disk(block_device_t *dev) {
    /* Проверяем, не является ли диск уже разделом */
    if (dev->ops == &part_ops) {
        return;
    }

    /* Сначала проверяем LBA 0 на защитный MBR или обычный MBR */
    uint8_t *lba0 = (uint8_t *)kmalloc(dev->sector_size);
    if (!lba0) return;

    if (blkdev_read(dev, 0, 1, lba0) != 0) {
        kfree(lba0);
        return;
    }

    mbr_sector_t *mbr = (mbr_sector_t *)lba0;
    bool protective = is_protective_mbr(mbr);
    kfree(lba0);

    /* Если найден защитный MBR, пробуем GPT */
    if (protective) {
        if (probe_gpt(dev)) {
            return;
        }
    }

    /* Если не protective GPT или если probe_gpt вернул false, пробуем обычный MBR */
    if (probe_mbr(dev)) {
        return;
    }

    /* На случай если GPT был без явного Protective MBR флага в LBA 0 */
    probe_gpt(dev);
}

void part_init(void) {
    /*
     * Собираем массив базовых дисков перед добавлением виртуальных устройств,
     * чтобы не сканировать только что зарегистрированные разделы.
     */
    block_device_t *disks[64];
    int disk_count = 0;

    for (block_device_t *d = drivelayer_get_all(); d != NULL; d = d->next) {
        if (d->ops != &part_ops && disk_count < 64) {
            disks[disk_count++] = d;
        }
    }

    for (int i = 0; i < disk_count; i++) {
        probe_disk(disks[i]);
    }
}

bool part_is_partition(const block_device_t *dev) {
    return dev && dev->ops == &part_ops;
}

int part_rescan(const char *disk_name, const block_device_t *busy_dev) {
    if (!disk_name) return -1;

    block_device_t *disk = drivelayer_find(disk_name);
    if (!disk || disk->ops == &part_ops) return -1;

    block_device_t *to_remove[64];
    int remove_count = 0;

    for (block_device_t *d = drivelayer_get_all(); d != NULL; d = d->next) {
        if (d->ops == &part_ops && d->priv) {
            part_device_priv_t *priv = (part_device_priv_t *)d->priv;
            if (priv->parent == disk) {
                if (busy_dev && d == busy_dev) {
                    return -2;
                }
                if (remove_count < 64) {
                    to_remove[remove_count++] = d;
                }
            }
        }
    }

    for (int i = 0; i < remove_count; i++) {
        block_device_t *vdev = to_remove[i];
        void *priv = vdev->priv;
        drivelayer_unregister(vdev);
        if (priv) kfree(priv);
        kfree(vdev);
    }

    probe_disk(disk);
    return 0;
}
