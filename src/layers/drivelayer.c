#include "drivelayer.h"
#include "string.h"
#include "screen.h"

static block_device_t *dev_list = NULL;

void drivelayer_register(block_device_t *dev) {
    if (!dev || !dev->ops || !dev->ops->read) return;
    dev->next = dev_list;
    dev_list = dev;
    printf("диски: зарегистрирован диск '%s' (%u секторов по %u байт), %s\n", dev->name, (uint32_t)dev->total_sectors, dev->sector_size, dev->read_only ? "только чтение" : "чтение-запись");
}

block_device_t *drivelayer_find(const char *name) {
    for (block_device_t *curr = dev_list; curr != NULL; curr = curr->next) {
        if (strcmp(curr->name, name) == 0) {
            return curr;
        }
    }
    return NULL;
}

int blkdev_read(block_device_t *dev, uint64_t lba, uint32_t count, void *buf) {
    if (!dev || !buf || count == 0) return -1;
    if (lba + count > dev->total_sectors) return -2;

    return dev->ops->read(dev, lba, count, buf);
}

int blkdev_write(block_device_t *dev, uint64_t lba, uint32_t count, const void *buf) {
    if (!dev || !buf || count == 0) return -1;
    if (dev->read_only || !dev->ops->write) return -3;
    if (lba + count > dev->total_sectors) return -2;

    return dev->ops->write(dev, lba, count, buf);
}
