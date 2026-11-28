#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "pci.h"
#include "drivelayer.h"

#define SATA_SIG_ATA    0x00000101
#define SATA_SIG_ATAPI  0xEB140101
#define SATA_SIG_SEMB   0xC33C0101
#define SATA_SIG_PM     0x96690101

#define HBA_PORT_DET_PRESENT    0x3
#define HBA_PORT_IPM_ACTIVE     0x1

#define HBA_PxCMD_ST    (1 << 0)
#define HBA_PxCMD_SUD   (1 << 1)
#define HBA_PxCMD_POD   (1 << 2)
#define HBA_PxCMD_CLO   (1 << 3)
#define HBA_PxCMD_FRE   (1 << 4)
#define HBA_PxCMD_FR    (1 << 14)
#define HBA_PxCMD_CR    (1 << 15)

#define HBA_PxIS_TFES   (1 << 30)

#define ATA_DEV_BUSY    0x80
#define ATA_DEV_DRQ     0x08

#define ATA_CMD_READ_DMA_EXT     0x25
#define ATA_CMD_WRITE_DMA_EXT    0x35
#define ATA_CMD_IDENTIFY         0xEC
#define ATA_CMD_IDENTIFY_PACKET  0xA1
#define ATA_CMD_PACKET           0xA0
#define ATA_CMD_FLUSH_CACHE_EXT  0xEA

#define ATAPI_CMD_READ12         0xA8
#define ATAPI_CMD_READ10         0x28
#define ATAPI_CMD_READ_CAPACITY  0x25

#define FIS_TYPE_REG_H2D         0x27

typedef volatile struct {
    uint32_t clb;
    uint32_t clbu;
    uint32_t fb;
    uint32_t fbu;
    uint32_t is;
    uint32_t ie;
    uint32_t cmd;
    uint32_t reserved0;
    uint32_t tfd;
    uint32_t sig;
    uint32_t ssts;
    uint32_t sctl;
    uint32_t serr;
    uint32_t sact;
    uint32_t ci;
    uint32_t sntf;
    uint32_t fbs;
    uint32_t reserved1[11];
    uint32_t vendor[4];
} __attribute__((packed)) hba_port_t;

typedef volatile struct {
    uint32_t cap;
    uint32_t ghc;
    uint32_t is;
    uint32_t pi;
    uint32_t vs;
    uint32_t ccc_ctl;
    uint32_t ccc_ports;
    uint32_t em_loc;
    uint32_t em_ctl;
    uint32_t cap2;
    uint32_t bohc;
    uint8_t  reserved[0xA0 - 0x2C];
    uint8_t  vendor[0x100 - 0xA0];
    hba_port_t ports[32];
} __attribute__((packed)) hba_mem_t;

typedef struct {
    uint16_t flags;
    uint16_t prdtl;
    volatile uint32_t prdbc;
    uint32_t ctba;
    uint32_t ctbau;
    uint32_t reserved[4];
} __attribute__((packed)) hba_cmd_header_t;

typedef struct {
    uint32_t dba;
    uint32_t dbau;
    uint32_t reserved;
    uint32_t dbc;
} __attribute__((packed)) hba_prdt_entry_t;

typedef struct {
    uint8_t  cfis[64];
    uint8_t  acmd[16];
    uint8_t  reserved[48];
    hba_prdt_entry_t prdt_entry[1];
} __attribute__((packed)) hba_cmd_tbl_t;

typedef struct {
    uint8_t  fis_type;
    uint8_t  pmport;
    uint8_t  command;
    uint8_t  featurel;

    uint8_t  lba0;
    uint8_t  lba1;
    uint8_t  lba2;
    uint8_t  device;

    uint8_t  lba3;
    uint8_t  lba4;
    uint8_t  lba5;
    uint8_t  featureh;

    uint8_t  countl;
    uint8_t  counth;
    uint8_t  icc;
    uint8_t  control;

    uint8_t  reserved[4];
} __attribute__((packed)) fis_reg_h2d_t;

typedef struct {
    hba_port_t        *port;
    int                port_num;
    bool               is_atapi;
    hba_cmd_header_t  *cmd_header;
    hba_cmd_tbl_t     *cmd_table;
    void              *bounce_buf;
    uint32_t           bounce_buf_size;
} ahci_device_t;

int ahci_init(pci_device_t *pci_dev);
int ahci_read(block_device_t *dev, uint64_t lba, uint32_t count, void *buf);
int ahci_write(block_device_t *dev, uint64_t lba, uint32_t count, const void *buf);
int ahci_flush(block_device_t *dev);
