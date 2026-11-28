#include "ahci.h"
#include "drivelayer.h"
#include "heap.h"
#include "pmm.h"
#include "vmm.h"
#include "string.h"
#include "screen.h"

static int ahci_disk_counter = 0;

static void make_ahci_name(char *dest, int num) {
    dest[0] = 'a';
    dest[1] = 'h';
    dest[2] = 'c';
    dest[3] = 'i';
    int pos = 4;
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

static void ahci_port_stop(hba_port_t *port) {
    port->cmd &= ~HBA_PxCMD_ST;
    port->cmd &= ~HBA_PxCMD_FRE;

    uint32_t timeout = 1000000;
    while (--timeout) {
        if (!(port->cmd & HBA_PxCMD_FR) && !(port->cmd & HBA_PxCMD_CR)) {
            break;
        }
    }
}

static void ahci_port_start(hba_port_t *port) {
    uint32_t timeout = 1000000;
    while ((port->cmd & HBA_PxCMD_CR) && --timeout);

    port->cmd |= HBA_PxCMD_FRE;
    port->cmd |= HBA_PxCMD_ST;
}

static int ahci_identify_ata(ahci_device_t *adev, uint64_t *out_sectors) {
    hba_cmd_header_t *hdr = &adev->cmd_header[0];
    hdr->flags = (sizeof(fis_reg_h2d_t) / sizeof(uint32_t));
    hdr->prdtl = 1;
    hdr->prdbc = 0;

    adev->cmd_table->prdt_entry[0].dba = (uint32_t)(uintptr_t)adev->bounce_buf;
    adev->cmd_table->prdt_entry[0].dbau = 0;
    adev->cmd_table->prdt_entry[0].reserved = 0;
    adev->cmd_table->prdt_entry[0].dbc = (512 - 1) | (1U << 31);

    fis_reg_h2d_t *fis = (fis_reg_h2d_t *)adev->cmd_table->cfis;
    memset(fis, 0, sizeof(fis_reg_h2d_t));
    fis->fis_type = FIS_TYPE_REG_H2D;
    fis->pmport = 0x80;
    fis->command = ATA_CMD_IDENTIFY;
    fis->device = 0;

    uint32_t spin = 1000000;
    while ((adev->port->tfd & (ATA_DEV_BUSY | ATA_DEV_DRQ)) && --spin);
    if (spin == 0) return -1;

    adev->port->is = adev->port->is;
    adev->port->ci = 1;

    while (1) {
        if ((adev->port->ci & 1) == 0) break;
        if (adev->port->is & HBA_PxIS_TFES) return -2;
    }

    if (adev->port->is & HBA_PxIS_TFES) return -3;
    if (adev->port->tfd & 1) return -4;

    uint16_t *id = (uint16_t *)adev->bounce_buf;
    uint64_t sectors = 0;

    if (id[83] & (1 << 10)) {
        sectors = ((uint64_t)id[103] << 48) |
                  ((uint64_t)id[102] << 32) |
                  ((uint64_t)id[101] << 16) |
                  ((uint64_t)id[100]);
    }
    if (sectors == 0) {
        sectors = ((uint32_t)id[61] << 16) | id[60];
    }

    *out_sectors = sectors;
    return 0;
}

static int atapi_read_capacity(ahci_device_t *adev, uint32_t *out_lba, uint32_t *out_block_size) {
    hba_cmd_header_t *hdr = &adev->cmd_header[0];
    hdr->flags = (sizeof(fis_reg_h2d_t) / sizeof(uint32_t)) | (1 << 5); // A = 1 (ATAPI)
    hdr->prdtl = 1;
    hdr->prdbc = 0;

    adev->cmd_table->prdt_entry[0].dba = (uint32_t)(uintptr_t)adev->bounce_buf;
    adev->cmd_table->prdt_entry[0].dbau = 0;
    adev->cmd_table->prdt_entry[0].reserved = 0;
    adev->cmd_table->prdt_entry[0].dbc = (8 - 1) | (1U << 31);

    fis_reg_h2d_t *fis = (fis_reg_h2d_t *)adev->cmd_table->cfis;
    memset(fis, 0, sizeof(fis_reg_h2d_t));
    fis->fis_type = FIS_TYPE_REG_H2D;
    fis->pmport = 0x80;
    fis->command = ATA_CMD_PACKET;
    fis->featurel = 1; // DMA
    fis->device = 0;

    memset(adev->cmd_table->acmd, 0, sizeof(adev->cmd_table->acmd));
    adev->cmd_table->acmd[0] = ATAPI_CMD_READ_CAPACITY;

    uint32_t spin = 1000000;
    while ((adev->port->tfd & (ATA_DEV_BUSY | ATA_DEV_DRQ)) && --spin);
    if (spin == 0) return -1;

    adev->port->is = adev->port->is;
    adev->port->ci = 1;

    while (1) {
        if ((adev->port->ci & 1) == 0) break;
        if (adev->port->is & HBA_PxIS_TFES) return -2;
    }

    if (adev->port->is & HBA_PxIS_TFES) return -3;
    if (adev->port->tfd & 1) return -4;

    uint8_t *resp = (uint8_t *)adev->bounce_buf;
    uint32_t last_lba = ((uint32_t)resp[0] << 24) |
                        ((uint32_t)resp[1] << 16) |
                        ((uint32_t)resp[2] << 8)  |
                        ((uint32_t)resp[3]);

    uint32_t block_size = ((uint32_t)resp[4] << 24) |
                          ((uint32_t)resp[5] << 16) |
                          ((uint32_t)resp[6] << 8)  |
                          ((uint32_t)resp[7]);

    if (block_size == 0) block_size = 2048;

    *out_lba = last_lba;
    *out_block_size = block_size;
    return 0;
}

static int atapi_read_blocks(ahci_device_t *adev, uint64_t lba, uint32_t count, void *buf, uint32_t sector_size) {
    if (!adev || !adev->port || !buf || count == 0) return -1;

    uint32_t max_blocks = adev->bounce_buf_size / sector_size;
    if (max_blocks == 0) max_blocks = 1;

    uint8_t *cur_buf = (uint8_t *)buf;

    while (count > 0) {
        uint32_t chunk = (count > max_blocks) ? max_blocks : count;
        uint32_t byte_count = chunk * sector_size;

        hba_cmd_header_t *hdr = &adev->cmd_header[0];
        hdr->flags = (sizeof(fis_reg_h2d_t) / sizeof(uint32_t)) | (1 << 5); // A = 1 (ATAPI)
        hdr->prdtl = 1;
        hdr->prdbc = 0;

        adev->cmd_table->prdt_entry[0].dba = (uint32_t)(uintptr_t)adev->bounce_buf;
        adev->cmd_table->prdt_entry[0].dbau = 0;
        adev->cmd_table->prdt_entry[0].reserved = 0;
        adev->cmd_table->prdt_entry[0].dbc = (byte_count - 1) | (1U << 31);

        fis_reg_h2d_t *fis = (fis_reg_h2d_t *)adev->cmd_table->cfis;
        memset(fis, 0, sizeof(fis_reg_h2d_t));
        fis->fis_type = FIS_TYPE_REG_H2D;
        fis->pmport = 0x80;
        fis->command = ATA_CMD_PACKET;
        fis->featurel = 1; // DMA
        fis->device = 0;

        memset(adev->cmd_table->acmd, 0, sizeof(adev->cmd_table->acmd));
        adev->cmd_table->acmd[0] = ATAPI_CMD_READ12;
        adev->cmd_table->acmd[1] = 0;
        adev->cmd_table->acmd[2] = (uint8_t)(lba >> 24);
        adev->cmd_table->acmd[3] = (uint8_t)(lba >> 16);
        adev->cmd_table->acmd[4] = (uint8_t)(lba >> 8);
        adev->cmd_table->acmd[5] = (uint8_t)(lba);
        adev->cmd_table->acmd[6] = (uint8_t)(chunk >> 24);
        adev->cmd_table->acmd[7] = (uint8_t)(chunk >> 16);
        adev->cmd_table->acmd[8] = (uint8_t)(chunk >> 8);
        adev->cmd_table->acmd[9] = (uint8_t)(chunk);
        adev->cmd_table->acmd[10] = 0;
        adev->cmd_table->acmd[11] = 0;

        uint32_t spin = 1000000;
        while ((adev->port->tfd & (ATA_DEV_BUSY | ATA_DEV_DRQ)) && --spin);
        if (spin == 0) {
            printf("ahci: atapi порт %d занят!\n", adev->port_num);
            return -2;
        }

        adev->port->is = adev->port->is;
        adev->port->ci = 1;

        while (1) {
            if ((adev->port->ci & 1) == 0) break;
            if (adev->port->is & HBA_PxIS_TFES) {
                printf("ahci: atapi TFES при чтении LBA=%u!\n", (uint32_t)lba);
                return -3;
            }
        }

        if (adev->port->is & HBA_PxIS_TFES) return -4;
        if (adev->port->tfd & 1) return -5;

        memcpy(cur_buf, adev->bounce_buf, byte_count);

        lba += chunk;
        cur_buf += byte_count;
        count -= chunk;
    }

    return 0;
}

static int ahci_transfer_ata(ahci_device_t *adev, bool write, uint64_t lba, uint32_t count, void *buf) {
    if (!adev || !adev->port || !buf || count == 0) return -1;

    uint32_t max_sectors = adev->bounce_buf_size / 512;
    if (max_sectors == 0) return -1;

    uint8_t *cur_buf = (uint8_t *)buf;

    while (count > 0) {
        uint32_t chunk = (count > max_sectors) ? max_sectors : count;
        uint32_t byte_count = chunk * 512;

        if (write) {
            memcpy(adev->bounce_buf, cur_buf, byte_count);
        }

        hba_cmd_header_t *hdr = &adev->cmd_header[0];
        hdr->flags = (sizeof(fis_reg_h2d_t) / sizeof(uint32_t)) | (write ? (1 << 6) : 0);
        hdr->prdtl = 1;
        hdr->prdbc = 0;

        adev->cmd_table->prdt_entry[0].dba = (uint32_t)(uintptr_t)adev->bounce_buf;
        adev->cmd_table->prdt_entry[0].dbau = 0;
        adev->cmd_table->prdt_entry[0].reserved = 0;
        adev->cmd_table->prdt_entry[0].dbc = (byte_count - 1) | (1U << 31);

        fis_reg_h2d_t *fis = (fis_reg_h2d_t *)adev->cmd_table->cfis;
        memset(fis, 0, sizeof(fis_reg_h2d_t));
        fis->fis_type = FIS_TYPE_REG_H2D;
        fis->pmport = 0x80;
        fis->command = write ? ATA_CMD_WRITE_DMA_EXT : ATA_CMD_READ_DMA_EXT;
        fis->device = 1 << 6;

        fis->lba0 = (uint8_t)(lba);
        fis->lba1 = (uint8_t)(lba >> 8);
        fis->lba2 = (uint8_t)(lba >> 16);
        fis->lba3 = (uint8_t)(lba >> 24);
        fis->lba4 = (uint8_t)(lba >> 32);
        fis->lba5 = (uint8_t)(lba >> 40);

        fis->countl = (uint8_t)(chunk & 0xFF);
        fis->counth = (uint8_t)((chunk >> 8) & 0xFF);

        uint32_t spin = 1000000;
        while ((adev->port->tfd & (ATA_DEV_BUSY | ATA_DEV_DRQ)) && --spin);
        if (spin == 0) {
            printf("ahci: таймаут ожидания порта %d!\n", adev->port_num);
            return -2;
        }

        adev->port->is = adev->port->is;
        adev->port->ci = 1;

        while (1) {
            if ((adev->port->ci & 1) == 0) {
                break;
            }
            if (adev->port->is & HBA_PxIS_TFES) {
                printf("ahci: ошибка TFES при %s LBA=%u!\n", write ? "записи" : "чтении", (uint32_t)lba);
                return -3;
            }
        }

        if (adev->port->is & HBA_PxIS_TFES) {
            printf("ahci: ошибка TFES после команды!\n");
            return -4;
        }
        if (adev->port->tfd & 1) {
            printf("ahci: ошибка TFD status=0x%x!\n", adev->port->tfd);
            return -5;
        }

        if (!write) {
            memcpy(cur_buf, adev->bounce_buf, byte_count);
        }

        lba += chunk;
        cur_buf += byte_count;
        count -= chunk;
    }

    return 0;
}

int ahci_read(block_device_t *dev, uint64_t lba, uint32_t count, void *buf) {
    if (!dev || !dev->priv) return -1;
    ahci_device_t *adev = (ahci_device_t *)dev->priv;
    if (adev->is_atapi) {
        return atapi_read_blocks(adev, lba, count, buf, dev->sector_size);
    }
    return ahci_transfer_ata(adev, false, lba, count, buf);
}

int ahci_write(block_device_t *dev, uint64_t lba, uint32_t count, const void *buf) {
    if (!dev || !dev->priv) return -1;
    ahci_device_t *adev = (ahci_device_t *)dev->priv;
    if (adev->is_atapi) {
        return -3; // Read-only media
    }
    return ahci_transfer_ata(adev, true, lba, count, (void *)buf);
}

int ahci_flush(block_device_t *dev) {
    if (!dev || !dev->priv) return -1;
    ahci_device_t *adev = (ahci_device_t *)dev->priv;
    if (adev->is_atapi) {
        return 0;
    }

    hba_cmd_header_t *hdr = &adev->cmd_header[0];
    hdr->flags = (sizeof(fis_reg_h2d_t) / sizeof(uint32_t)) | (1 << 6);
    hdr->prdtl = 0;
    hdr->prdbc = 0;

    fis_reg_h2d_t *fis = (fis_reg_h2d_t *)adev->cmd_table->cfis;
    memset(fis, 0, sizeof(fis_reg_h2d_t));
    fis->fis_type = FIS_TYPE_REG_H2D;
    fis->pmport = 0x80;
    fis->command = ATA_CMD_FLUSH_CACHE_EXT;
    fis->device = 1 << 6;

    uint32_t spin = 1000000;
    while ((adev->port->tfd & (ATA_DEV_BUSY | ATA_DEV_DRQ)) && --spin);
    if (spin == 0) return -1;

    adev->port->is = adev->port->is;
    adev->port->ci = 1;

    while (1) {
        if ((adev->port->ci & 1) == 0) break;
        if (adev->port->is & HBA_PxIS_TFES) return -1;
    }
    if (adev->port->is & HBA_PxIS_TFES) return -1;
    if (adev->port->tfd & 1) return -1;

    return 0;
}

static const block_ops_t ahci_ops = {
    .read  = ahci_read,
    .write = ahci_write,
    .flush = ahci_flush
};

static void ahci_init_port(hba_port_t *port, int port_no, bool is_atapi) {
    ahci_port_stop(port);

    void *clb_page = pmm_alloc();
    if (!clb_page) {
        printf("ahci: ошибка выделения памяти под CLB/FB порта %d!\n", port_no);
        return;
    }
    memset(clb_page, 0, 4096);

    uint32_t clb_phys = (uint32_t)(uintptr_t)clb_page;
    uint32_t fb_phys = clb_phys + 1024;

    port->clb = clb_phys;
    port->clbu = 0;
    port->fb = fb_phys;
    port->fbu = 0;

    void *tbl_page = pmm_alloc();
    if (!tbl_page) {
        printf("ahci: ошибка выделения памяти под command table порта %d!\n", port_no);
        pmm_free(clb_page);
        return;
    }
    memset(tbl_page, 0, 4096);
    uint32_t tbl_phys = (uint32_t)(uintptr_t)tbl_page;

    hba_cmd_header_t *cmd_hdr = (hba_cmd_header_t *)clb_page;
    cmd_hdr[0].ctba = tbl_phys;
    cmd_hdr[0].ctbau = 0;

    size_t bounce_pages = 16;
    void *bounce = pmm_alloc_contiguous(bounce_pages);
    if (!bounce) {
        bounce_pages = 1;
        bounce = pmm_alloc();
        if (!bounce) {
            printf("ahci: ошибка выделения bounce buffer порта %d!\n", port_no);
            pmm_free(tbl_page);
            pmm_free(clb_page);
            return;
        }
    }
    memset(bounce, 0, bounce_pages * 4096);

    port->serr = 0xFFFFFFFF;
    port->is = 0xFFFFFFFF;

    ahci_port_start(port);

    ahci_device_t *adev = (ahci_device_t *)kmalloc(sizeof(ahci_device_t));
    if (!adev) {
        printf("ahci: ошибка kmalloc для ahci_device_t!\n");
        return;
    }
    adev->port = port;
    adev->port_num = port_no;
    adev->is_atapi = is_atapi;
    adev->cmd_header = cmd_hdr;
    adev->cmd_table = (hba_cmd_tbl_t *)tbl_page;
    adev->bounce_buf = bounce;
    adev->bounce_buf_size = bounce_pages * 4096;

    uint64_t total_sectors = 0;
    uint32_t sector_size = 512;
    bool read_only = false;

    if (is_atapi) {
        uint32_t last_lba = 0;
        uint32_t blk_size = 2048;
        int cap_res = atapi_read_capacity(adev, &last_lba, &blk_size);
        if (cap_res != 0 || last_lba == 0) {
            // Диск отсутствует в приводе
            pmm_free(adev->bounce_buf);
            pmm_free(adev->cmd_table);
            kfree(adev);
            return;
        }
        total_sectors = (uint64_t)last_lba + 1;
        sector_size = blk_size;
        read_only = true;
    } else {
        int ident_res = ahci_identify_ata(adev, &total_sectors);
        if (ident_res != 0 || total_sectors == 0) {
            printf("ahci: не удалось выполнить IDENTIFY на порту %d (код=%d)\n", port_no, ident_res);
            return;
        }
        sector_size = 512;
        read_only = false;
    }

    block_device_t *blk = (block_device_t *)kmalloc(sizeof(block_device_t));
    if (!blk) {
        printf("ahci: ошибка kmalloc для block_device_t!\n");
        kfree(adev);
        return;
    }
    memset(blk, 0, sizeof(block_device_t));
    make_ahci_name(blk->name, ahci_disk_counter++);
    blk->sector_size = sector_size;
    blk->total_sectors = total_sectors;
    blk->read_only = read_only;
    blk->hotplug = (port->cmd & (1 << 18)) != 0 || is_atapi; // HPCP (Hot Plug Capable Port) или ATAPI
    blk->ops = &ahci_ops;
    blk->priv = adev;

    drivelayer_register(blk);
}

int ahci_init(pci_device_t *pci_dev) {
    if (!pci_dev) return -1;

    uint16_t cmd = pci_read16(pci_dev->bus, pci_dev->slot, pci_dev->func, PCI_COMMAND);
    cmd |= (PCI_CMD_BUS_MASTER | PCI_CMD_MEM_SPACE);
    pci_write16(pci_dev->bus, pci_dev->slot, pci_dev->func, PCI_COMMAND, cmd);

    uint32_t bar5 = pci_dev->bar[5];
    if (bar5 == 0 || (bar5 & 1)) {
        printf("ahci: неверный BAR5 0x%x\n", bar5);
        return -2;
    }

    uint32_t bar_size = pci_get_bar_size(pci_dev, 5);
    if (bar_size < 4096) bar_size = 4096;
    if (bar_size > 0x100000) bar_size = 0x100000;

    uintptr_t phys_base = bar5 & ~0xFFF;
    for (uintptr_t offset = 0; offset < bar_size; offset += 4096) {
        vmm_map_page(kernel_dir, phys_base + offset, phys_base + offset, PAGE_PRESENT | PAGE_WRITABLE);
        if (current_dir && current_dir != kernel_dir) {
            vmm_map_page(current_dir, phys_base + offset, phys_base + offset, PAGE_PRESENT | PAGE_WRITABLE);
        }
    }

    hba_mem_t *abar = (hba_mem_t *)(uintptr_t)phys_base;

    if (abar->cap2 & (1 << 0)) {
        abar->bohc |= (1 << 1);
        uint32_t timeout = 1000000;
        while ((abar->bohc & (1 << 0)) && --timeout);
    }

    abar->ghc |= (1U << 31);

    uint32_t pi = abar->pi;
    for (int i = 0; i < 32; i++) {
        if (pi & (1 << i)) {
            hba_port_t *port = &abar->ports[i];
            uint32_t ssts = port->ssts;
            uint8_t det = ssts & 0x0F;
            uint8_t ipm = (ssts >> 8) & 0x0F;

            if (det == HBA_PORT_DET_PRESENT && ipm == HBA_PORT_IPM_ACTIVE) {
                if (port->sig == SATA_SIG_ATA) {
                    ahci_init_port(port, i, false);
                } else if (port->sig == SATA_SIG_ATAPI) {
                    ahci_init_port(port, i, true);
                }
            }
        }
    }

    return 0;
}
