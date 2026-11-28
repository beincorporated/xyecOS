#include "ide.h"
#include "drivelayer.h"
#include "heap.h"
#include "pmm.h"
#include "string.h"
#include "screen.h"
#include "io.h"

#define ATA_CMD_READ_PIO          0x20
#define ATA_CMD_READ_PIO_EXT      0x24
#define ATA_CMD_READ_DMA          0xC8
#define ATA_CMD_READ_DMA_EXT      0x25
#define ATA_CMD_WRITE_PIO         0x30
#define ATA_CMD_WRITE_PIO_EXT     0x34
#define ATA_CMD_WRITE_DMA         0xCA
#define ATA_CMD_WRITE_DMA_EXT     0x35
#define ATA_CMD_IDENTIFY          0xEC
#define ATA_CMD_IDENTIFY_PACKET   0xA1
#define ATA_CMD_PACKET            0xA0
#define ATA_CMD_FLUSH_CACHE       0xE7
#define ATA_CMD_FLUSH_CACHE_EXT   0xEA

#define ATAPI_CMD_READ12          0xA8
#define ATAPI_CMD_READ10          0x28
#define ATAPI_CMD_READ_CAPACITY   0x25

#define ATA_SR_BSY                0x80
#define ATA_SR_DRDY               0x40
#define ATA_SR_DF                 0x20
#define ATA_SR_DSC                0x10
#define ATA_SR_DRQ                0x08
#define ATA_SR_CORR               0x04
#define ATA_SR_IDX                0x02
#define ATA_SR_ERR                0x01

static int ide_disk_counter = 0;

static void make_ide_name(char *dest, int num) {
    dest[0] = 'i';
    dest[1] = 'd';
    dest[2] = 'e';
    int pos = 3;
    if (num == 0) {
        dest[pos++] = '0';
    } else {
        char tmp[10];
        int tpos = 0;
        int n = num;
        while (n > 0) {
            tmp[tpos++] = '0' + (n % 10);
            n /= 10;
        }
        while (tpos > 0) {
            dest[pos++] = tmp[--tpos];
        }
    }
    dest[pos] = '\0';
}

static void ide_delay(uint16_t ctrl_base) {
    inb(ctrl_base);
    inb(ctrl_base);
    inb(ctrl_base);
    inb(ctrl_base);
}

static int ide_wait_busy(uint16_t io_base) {
    uint32_t timeout = 100000;
    while ((inb(io_base + 7) & ATA_SR_BSY) && --timeout);
    return (timeout > 0) ? 0 : -1;
}

static int ide_wait_ready(uint16_t io_base) {
    uint32_t timeout = 100000;
    while (--timeout) {
        uint8_t status = inb(io_base + 7);
        if (!(status & ATA_SR_BSY) && (status & (ATA_SR_DRQ | ATA_SR_ERR))) {
            return (status & ATA_SR_ERR) ? -1 : 0;
        }
    }
    return -1;
}

static void ide_select_drive(uint16_t io_base, uint8_t drive, uint8_t head_bits) {
    outb(io_base + 6, (uint8_t)((drive == 0 ? 0xA0 : 0xB0) | (head_bits & 0x0F)));
}

static int ide_identify(uint16_t io_base, uint16_t ctrl_base, uint8_t drive, uint8_t *type, uint64_t *sectors, bool *dma_ok) {
    ide_select_drive(io_base, drive, 0);
    ide_delay(ctrl_base);

    outb(io_base + 2, 0);
    outb(io_base + 3, 0);
    outb(io_base + 4, 0);
    outb(io_base + 5, 0);

    outb(io_base + 7, ATA_CMD_IDENTIFY);
    ide_delay(ctrl_base);

    uint8_t status = inb(io_base + 7);
    if (status == 0) {
        return -1; // Устройство отсутствует
    }

    uint8_t dev_type = IDE_ATA;
    uint32_t timeout = 20000;
    while ((inb(io_base + 7) & ATA_SR_BSY) && --timeout);

    uint8_t cl = inb(io_base + 4);
    uint8_t ch = inb(io_base + 5);

    if (cl == 0x14 && ch == 0xEB) {
        dev_type = IDE_ATAPI;
    } else if (cl == 0x69 && ch == 0x96) {
        dev_type = IDE_ATAPI;
    }

    if (dev_type == IDE_ATAPI) {
        outb(io_base + 7, ATA_CMD_IDENTIFY_PACKET);
        ide_delay(ctrl_base);
    }

    timeout = 100000;
    while (--timeout) {
        status = inb(io_base + 7);
        if (!(status & ATA_SR_BSY)) {
            if (status & ATA_SR_ERR) return -2;
            if (status & ATA_SR_DRQ) break;
        }
    }
    if (timeout == 0) return -3;

    uint16_t buf[256];
    for (int i = 0; i < 256; i++) {
        buf[i] = inw(io_base);
    }

    *type = dev_type;
    *dma_ok = (buf[49] & (1 << 8)) != 0;

    if (dev_type == IDE_ATA) {
        uint64_t total = 0;
        if (buf[83] & (1 << 10)) {
            total = ((uint64_t)buf[103] << 48) |
                    ((uint64_t)buf[102] << 32) |
                    ((uint64_t)buf[101] << 16) |
                    ((uint64_t)buf[100]);
        }
        if (total == 0) {
            total = ((uint32_t)buf[61] << 16) | buf[60];
        }
        *sectors = total;
    } else {
        *sectors = 0;
    }

    return 0;
}

static int atapi_read_capacity_pio(uint16_t io_base, uint16_t ctrl_base, uint8_t drive, uint32_t *out_lba, uint32_t *out_block_size) {
    if (ide_wait_busy(io_base) != 0) return -1;
    ide_select_drive(io_base, drive, 0);
    ide_delay(ctrl_base);

    outb(io_base + 1, 0); // PIO
    outb(io_base + 4, 8 & 0xFF);
    outb(io_base + 5, 8 >> 8);
    outb(io_base + 7, ATA_CMD_PACKET);

    if (ide_wait_ready(io_base) != 0) return -2;

    uint8_t packet[12] = {0};
    packet[0] = ATAPI_CMD_READ_CAPACITY;

    for (int i = 0; i < 6; i++) {
        outw(io_base, ((uint16_t *)packet)[i]);
    }

    if (ide_wait_ready(io_base) != 0) return -3;

    uint16_t data[4];
    for (int i = 0; i < 4; i++) {
        data[i] = inw(io_base);
    }

    uint8_t *raw = (uint8_t *)data;
    uint32_t last_lba = ((uint32_t)raw[0] << 24) | ((uint32_t)raw[1] << 16) | ((uint32_t)raw[2] << 8) | raw[3];
    uint32_t blk_size = ((uint32_t)raw[4] << 24) | ((uint32_t)raw[5] << 16) | ((uint32_t)raw[6] << 8) | raw[7];

    if (blk_size == 0) blk_size = 2048;

    *out_lba = last_lba;
    *out_block_size = blk_size;
    return 0;
}

static int atapi_read_blocks_dma(ide_device_t *idev, uint64_t lba, uint32_t count, void *buf, uint32_t sector_size) {
    uint32_t max_blocks = idev->bounce_size / sector_size;
    if (max_blocks == 0) max_blocks = 1;

    uint8_t *cur_buf = (uint8_t *)buf;

    while (count > 0) {
        uint32_t chunk = (count > max_blocks) ? max_blocks : count;
        uint32_t bytes = chunk * sector_size;

        idev->prdt[0].phys_addr = (uint32_t)(uintptr_t)idev->bounce_buf;
        idev->prdt[0].byte_count = (uint16_t)bytes;
        idev->prdt[0].reserved_eot = 0x8000;

        outb(idev->bm_base + 0x02, inb(idev->bm_base + 0x02) | 0x06);
        outl(idev->bm_base + 0x04, idev->prdt_phys);
        outb(idev->bm_base + 0x00, IDE_BM_CMD_READ);

        if (ide_wait_busy(idev->io_base) != 0) return -1;
        ide_select_drive(idev->io_base, idev->drive, 0);
        ide_delay(idev->ctrl_base);

        outb(idev->io_base + 1, 0x01); // DMA mode
        outb(idev->io_base + 4, 0x00);
        outb(idev->io_base + 5, 0x00);
        outb(idev->io_base + 7, ATA_CMD_PACKET);

        if (ide_wait_ready(idev->io_base) != 0) return -2;

        uint8_t packet[12] = {0};
        packet[0] = ATAPI_CMD_READ12;
        packet[2] = (uint8_t)(lba >> 24);
        packet[3] = (uint8_t)(lba >> 16);
        packet[4] = (uint8_t)(lba >> 8);
        packet[5] = (uint8_t)(lba);
        packet[6] = (uint8_t)(chunk >> 24);
        packet[7] = (uint8_t)(chunk >> 16);
        packet[8] = (uint8_t)(chunk >> 8);
        packet[9] = (uint8_t)(chunk);

        for (int i = 0; i < 6; i++) {
            outw(idev->io_base, ((uint16_t *)packet)[i]);
        }

        outb(idev->bm_base + 0x00, IDE_BM_CMD_READ | IDE_BM_CMD_START);

        uint32_t timeout = 500000;
        uint8_t bm_status = 0;
        while (--timeout) {
            bm_status = inb(idev->bm_base + 0x02);
            if (!(bm_status & IDE_BM_STATUS_ACT)) break;
        }

        outb(idev->bm_base + 0x00, 0);

        if (timeout == 0 || (bm_status & IDE_BM_STATUS_ERR)) {
            printf("ide: atapi DMA таймаут/ошибка (bm_status=0x%x)\n", bm_status);
            return -3;
        }

        memcpy(cur_buf, idev->bounce_buf, bytes);

        lba += chunk;
        cur_buf += bytes;
        count -= chunk;
    }

    return 0;
}

static int ata_transfer_dma(ide_device_t *idev, bool write, uint64_t lba, uint32_t count, void *buf) {
    uint32_t max_sectors = idev->bounce_size / 512;
    if (max_sectors == 0) max_sectors = 1;

    uint8_t *cur_buf = (uint8_t *)buf;

    while (count > 0) {
        uint32_t chunk = (count > max_sectors) ? max_sectors : count;
        uint32_t bytes = chunk * 512;

        if (write) {
            memcpy(idev->bounce_buf, cur_buf, bytes);
        }

        idev->prdt[0].phys_addr = (uint32_t)(uintptr_t)idev->bounce_buf;
        idev->prdt[0].byte_count = (uint16_t)bytes;
        idev->prdt[0].reserved_eot = 0x8000;

        outb(idev->bm_base + 0x02, inb(idev->bm_base + 0x02) | 0x06);
        outl(idev->bm_base + 0x04, idev->prdt_phys);

        uint8_t bm_cmd = write ? 0 : IDE_BM_CMD_READ;
        outb(idev->bm_base + 0x00, bm_cmd);

        if (ide_wait_busy(idev->io_base) != 0) return -1;

        bool use_lba48 = (lba + chunk > 0x0FFFFFFF) || (chunk > 256);

        if (use_lba48) {
            ide_select_drive(idev->io_base, idev->drive, 0x40);
            ide_delay(idev->ctrl_base);

            outb(idev->io_base + 2, (uint8_t)(chunk >> 8));
            outb(idev->io_base + 3, (uint8_t)(lba >> 24));
            outb(idev->io_base + 4, (uint8_t)(lba >> 32));
            outb(idev->io_base + 5, (uint8_t)(lba >> 40));

            outb(idev->io_base + 2, (uint8_t)(chunk & 0xFF));
            outb(idev->io_base + 3, (uint8_t)(lba & 0xFF));
            outb(idev->io_base + 4, (uint8_t)((lba >> 8) & 0xFF));
            outb(idev->io_base + 5, (uint8_t)((lba >> 16) & 0xFF));

            outb(idev->io_base + 7, write ? ATA_CMD_WRITE_DMA_EXT : ATA_CMD_READ_DMA_EXT);
        } else {
            ide_select_drive(idev->io_base, idev->drive, (uint8_t)(0x40 | ((lba >> 24) & 0x0F)));
            ide_delay(idev->ctrl_base);

            outb(idev->io_base + 2, (uint8_t)(chunk == 256 ? 0 : chunk));
            outb(idev->io_base + 3, (uint8_t)(lba & 0xFF));
            outb(idev->io_base + 4, (uint8_t)((lba >> 8) & 0xFF));
            outb(idev->io_base + 5, (uint8_t)((lba >> 16) & 0xFF));

            outb(idev->io_base + 7, write ? ATA_CMD_WRITE_DMA : ATA_CMD_READ_DMA);
        }

        outb(idev->bm_base + 0x00, bm_cmd | IDE_BM_CMD_START);

        uint32_t timeout = 500000;
        uint8_t bm_status = 0;
        while (--timeout) {
            bm_status = inb(idev->bm_base + 0x02);
            if (!(bm_status & IDE_BM_STATUS_ACT)) break;
        }

        outb(idev->bm_base + 0x00, 0);

        if (timeout == 0 || (bm_status & IDE_BM_STATUS_ERR)) {
            printf("ide: ata DMA таймаут/ошибка (bm_status=0x%x)\n", bm_status);
            return -2;
        }

        if (!write) {
            memcpy(cur_buf, idev->bounce_buf, bytes);
        }

        lba += chunk;
        cur_buf += bytes;
        count -= chunk;
    }

    return 0;
}

int ide_read(block_device_t *dev, uint64_t lba, uint32_t count, void *buf) {
    if (!dev || !dev->priv) return -1;
    ide_device_t *idev = (ide_device_t *)dev->priv;
    if (idev->type == IDE_ATAPI) {
        return atapi_read_blocks_dma(idev, lba, count, buf, dev->sector_size);
    }
    return ata_transfer_dma(idev, false, lba, count, buf);
}

int ide_write(block_device_t *dev, uint64_t lba, uint32_t count, const void *buf) {
    if (!dev || !dev->priv) return -1;
    ide_device_t *idev = (ide_device_t *)dev->priv;
    if (idev->type == IDE_ATAPI) {
        return -3; // Read-only
    }
    return ata_transfer_dma(idev, true, lba, count, (void *)buf);
}

int ide_flush(block_device_t *dev) {
    if (!dev || !dev->priv) return -1;
    ide_device_t *idev = (ide_device_t *)dev->priv;
    if (idev->type == IDE_ATAPI) return 0;

    if (ide_wait_busy(idev->io_base) != 0) return -1;
    ide_select_drive(idev->io_base, idev->drive, 0);
    outb(idev->io_base + 7, ATA_CMD_FLUSH_CACHE_EXT);
    return ide_wait_busy(idev->io_base);
}

static const block_ops_t ide_ops = {
    .read  = ide_read,
    .write = ide_write,
    .flush = ide_flush
};

static void ide_setup_port(uint16_t io_base, uint16_t ctrl_base, uint16_t bm_base, uint8_t drive) {
    uint8_t type = 0;
    uint64_t sectors = 0;
    bool dma_ok = false;

    int res = ide_identify(io_base, ctrl_base, drive, &type, &sectors, &dma_ok);
    if (res != 0) {
        return;
    }

    void *prdt_page = pmm_alloc();
    if (!prdt_page) return;
    memset(prdt_page, 0, 4096);

    size_t bounce_pages = 16;
    void *bounce = pmm_alloc_contiguous(bounce_pages);
    if (!bounce) {
        bounce_pages = 1;
        bounce = pmm_alloc();
        if (!bounce) {
            pmm_free(prdt_page);
            return;
        }
    }
    memset(bounce, 0, bounce_pages * 4096);

    ide_device_t *idev = (ide_device_t *)kmalloc(sizeof(ide_device_t));
    if (!idev) return;

    idev->io_base = io_base;
    idev->ctrl_base = ctrl_base;
    idev->bm_base = bm_base;
    idev->drive = drive;
    idev->type = type;
    idev->dma_capable = dma_ok;
    idev->prdt = (ide_prd_t *)prdt_page;
    idev->prdt_phys = (uint32_t)(uintptr_t)prdt_page;
    idev->bounce_buf = bounce;
    idev->bounce_size = bounce_pages * 4096;

    uint32_t sector_size = 512;
    bool read_only = false;

    if (type == IDE_ATAPI) {
        uint32_t last_lba = 0;
        uint32_t blk_size = 2048;
        int cap_res = atapi_read_capacity_pio(io_base, ctrl_base, drive, &last_lba, &blk_size);
        if (cap_res != 0 || last_lba == 0) {
            // Диск отсутствует в приводе
            pmm_free(idev->bounce_buf);
            pmm_free(idev->prdt);
            kfree(idev);
            return;
        }
        sectors = (uint64_t)last_lba + 1;
        sector_size = blk_size;
        read_only = true;
    } else {
        if (sectors == 0) {
            pmm_free(idev->bounce_buf);
            pmm_free(idev->prdt);
            kfree(idev);
            return;
        }
    }

    block_device_t *blk = (block_device_t *)kmalloc(sizeof(block_device_t));
    if (!blk) return;
    memset(blk, 0, sizeof(block_device_t));

    make_ide_name(blk->name, ide_disk_counter++);
    blk->sector_size = sector_size;
    blk->total_sectors = sectors;
    blk->read_only = read_only;
    blk->hotplug = (type == IDE_ATAPI); // Оптические приводы со сменным носителем
    blk->ops = &ide_ops;
    blk->priv = idev;

    drivelayer_register(blk);
}

int ide_init(pci_device_t *pci_dev) {
    if (!pci_dev) return -1;

    // Включаем Bus Master и I/O Space в PCI
    uint16_t cmd = pci_read16(pci_dev->bus, pci_dev->slot, pci_dev->func, PCI_COMMAND);
    cmd |= (PCI_CMD_BUS_MASTER | PCI_CMD_IO_SPACE);
    pci_write16(pci_dev->bus, pci_dev->slot, pci_dev->func, PCI_COMMAND, cmd);

    uint16_t bm_base = (uint16_t)(pci_dev->bar[4] & ~0x03);

    // Primary channel
    ide_setup_port(0x1F0, 0x3F6, bm_base + 0x00, 0); // Primary Master
    ide_setup_port(0x1F0, 0x3F6, bm_base + 0x00, 1); // Primary Slave

    // Secondary channel
    ide_setup_port(0x170, 0x376, bm_base + 0x08, 0); // Secondary Master
    ide_setup_port(0x170, 0x376, bm_base + 0x08, 1); // Secondary Slave

    return 0;
}
