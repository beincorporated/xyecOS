#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef struct block_device block_device_t;
typedef struct {
    int (*read)(block_device_t *dev, uint64_t lba, uint32_t count, void *buf);
    int (*write)(block_device_t *dev, uint64_t lba, uint32_t count, const void *buf);
    int (*flush)(block_device_t *dev);
} block_ops_t;

struct block_device {
    char name[16];
    uint32_t sector_size;
    uint64_t total_sectors;
    bool read_only;
    bool hotplug;

    const block_ops_t *ops;
    void *priv;

    block_device_t *next;
};

void drivelayer_register(block_device_t *dev);
void drivelayer_unregister(block_device_t *dev);
int drivelayer_flush_all(void);
block_device_t *drivelayer_find(const char *name);
block_device_t *drivelayer_get_all(void);
int blkdev_read(block_device_t *dev, uint64_t lba, uint32_t count, void *buf);
int blkdev_write(block_device_t *dev, uint64_t lba, uint32_t count, const void *buf);
int blkdev_flush(block_device_t *dev);
