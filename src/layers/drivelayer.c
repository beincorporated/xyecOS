#include "drivelayer.h"
#include "string.h"
#include "screen.h"

static block_device_t *dev_list = NULL;

void drivelayer_register(block_device_t *dev) {
    if (!dev || !dev->ops || !dev->ops->read) return;
    dev->next = dev_list;
    dev_list = dev;
    printf("диски: зарегистрирован диск '%s' (%u секторов по %u байт), %s, %s\n",
           dev->name, (uint32_t)dev->total_sectors, dev->sector_size,
           dev->read_only ? "только чтение" : "чтение-запись",
           dev->hotplug ? "hotplug" : "несъемный");
}

void drivelayer_unregister(block_device_t *dev) {
    if (!dev) return;

    if (dev->ops && dev->ops->flush) {
        dev->ops->flush(dev);
    }

    if (dev_list == dev) {
        dev_list = dev->next;
        printf("диски: разрегистрирован диск '%s'\n", dev->name);
        return;
    }

    for (block_device_t *curr = dev_list; curr != NULL; curr = curr->next) {
        if (curr->next == dev) {
            curr->next = dev->next;
            printf("диски: разрегистрирован диск '%s'\n", dev->name);
            return;
        }
    }
}

int drivelayer_flush_all(void) {
    int err = 0;
    for (block_device_t *curr = dev_list; curr != NULL; curr = curr->next) {
        if (curr->ops && curr->ops->flush) {
            int r = curr->ops->flush(curr);
            if (r != 0) err = r;
        }
    }
    return err;
}

block_device_t *drivelayer_find(const char *name) {
    for (block_device_t *curr = dev_list; curr != NULL; curr = curr->next) {
        if (strcmp(curr->name, name) == 0) {
            return curr;
        }
    }
    return NULL;
}

block_device_t *drivelayer_get_all(void) {
    return dev_list;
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

int blkdev_flush(block_device_t *dev) {
    if (!dev) return -1;
    if (dev->ops && dev->ops->flush) {
        return dev->ops->flush(dev);
    }
    return 0;
}
