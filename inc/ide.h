#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "pci.h"
#include "drivelayer.h"

#define IDE_ATA        0x00
#define IDE_ATAPI      0x01

#define IDE_BM_CMD_START   0x01
#define IDE_BM_CMD_READ    0x08
#define IDE_BM_STATUS_ACT  0x01
#define IDE_BM_STATUS_ERR  0x02
#define IDE_BM_STATUS_INTR 0x04

typedef struct {
    uint32_t phys_addr;
    uint16_t byte_count;
    uint16_t reserved_eot;
} __attribute__((packed)) ide_prd_t;

typedef struct {
    uint16_t io_base;
    uint16_t ctrl_base;
    uint16_t bm_base;
    uint8_t  drive; // 0 = Master (0xA0), 1 = Slave (0xB0)
    uint8_t  type;  // IDE_ATA или IDE_ATAPI
    bool     dma_capable;

    ide_prd_t *prdt;
    uint32_t  prdt_phys;
    void      *bounce_buf;
    uint32_t  bounce_size;
} ide_device_t;

int ide_init(pci_device_t *pci_dev);
int ide_read(block_device_t *dev, uint64_t lba, uint32_t count, void *buf);
int ide_write(block_device_t *dev, uint64_t lba, uint32_t count, const void *buf);
int ide_flush(block_device_t *dev);
