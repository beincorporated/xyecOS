#include "pci.h"
#include "io.h"
#include "locks.h"
#include "screen.h"

#define MAX_PCI_DEVICES 64

static pci_device_t pci_devices[MAX_PCI_DEVICES];
static size_t pci_device_count = 0;
static spinlock_t pci_lock;

static uint32_t scanned_buses[8];

static inline bool bus_is_scanned(uint8_t bus) {
    return (scanned_buses[bus / 32] & (1U << (bus % 32))) != 0;
}

static inline void bus_mark_scanned(uint8_t bus) {
    scanned_buses[bus / 32] |= (1U << (bus % 32));
}

static inline uint32_t pci_make_address(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    return (uint32_t)(
        (1U << 31) |
        ((uint32_t)bus  << 16) |
        ((uint32_t)(slot & 0x1F) << 11) |
        ((uint32_t)(func & 0x07) << 8) |
        (offset & 0xFC)
    );
}

uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t addr = pci_make_address(bus, slot, func, offset);

    spinlock_acquire(&pci_lock);
    outl(PCI_CONFIG_ADDRESS, addr);
    uint32_t val = inl(PCI_CONFIG_DATA);
    spinlock_release(&pci_lock);

    return val;
}

uint16_t pci_read16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t val = pci_read32(bus, slot, func, offset);
    return (uint16_t)((val >> ((offset & 2) * 8)) & 0xFFFF);
}

uint8_t pci_read8(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t val = pci_read32(bus, slot, func, offset);
    return (uint8_t)((val >> ((offset & 3) * 8)) & 0xFF);
}

void pci_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value) {
    uint32_t addr = pci_make_address(bus, slot, func, offset);

    spinlock_acquire(&pci_lock);
    outl(PCI_CONFIG_ADDRESS, addr);
    outl(PCI_CONFIG_DATA, value);
    spinlock_release(&pci_lock);
}

void pci_write16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint16_t value) {
    uint32_t addr = pci_make_address(bus, slot, func, offset);
    uint8_t shift = (offset & 2) * 8;

    spinlock_acquire(&pci_lock);
    outl(PCI_CONFIG_ADDRESS, addr);
    uint32_t cur = inl(PCI_CONFIG_DATA);
    cur = (cur & ~(0xFFFFU << shift)) | ((uint32_t)value << shift);
    outl(PCI_CONFIG_ADDRESS, addr);
    outl(PCI_CONFIG_DATA, cur);
    spinlock_release(&pci_lock);
}

void pci_write8(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint8_t value) {
    uint32_t addr = pci_make_address(bus, slot, func, offset);
    uint8_t shift = (offset & 3) * 8;

    spinlock_acquire(&pci_lock);
    outl(PCI_CONFIG_ADDRESS, addr);
    uint32_t cur = inl(PCI_CONFIG_DATA);
    cur = (cur & ~(0xFFU << shift)) | ((uint32_t)value << shift);
    outl(PCI_CONFIG_ADDRESS, addr);
    outl(PCI_CONFIG_DATA, cur);
    spinlock_release(&pci_lock);
}

static void pci_scan_bus(uint8_t bus);

static void pci_check_function(uint8_t bus, uint8_t slot, uint8_t func) {
    uint16_t vendor = pci_read16(bus, slot, func, PCI_VENDOR_ID);
    if (vendor == 0xFFFF) return;

    uint8_t class_code = pci_read8(bus, slot, func, PCI_CLASS);
    uint8_t subclass   = pci_read8(bus, slot, func, PCI_SUBCLASS);
    uint8_t header     = pci_read8(bus, slot, func, PCI_HEADER_TYPE) & 0x7F;

    if (pci_device_count < MAX_PCI_DEVICES) {
        pci_device_t *dev = &pci_devices[pci_device_count++];
        dev->bus        = bus;
        dev->slot       = slot;
        dev->func       = func;
        dev->vendor_id  = vendor;
        dev->device_id  = pci_read16(bus, slot, func, PCI_DEVICE_ID);
        dev->class_code = class_code;
        dev->subclass   = subclass;
        dev->prog_if    = pci_read8(bus, slot, func, PCI_PROG_IF);
        dev->irq        = pci_read8(bus, slot, func, PCI_INTERRUPT_LINE);

        if (header == 0x00) {
            for (int i = 0; i < 6; i++) {
                dev->bar[i] = pci_read32(bus, slot, func, PCI_BAR0 + i * 4);
            }
        } else {
            for (int i = 0; i < 6; i++) {
                dev->bar[i] = 0;
            }
        }
    }

    if (class_code == 0x06 && subclass == 0x04) {
        uint8_t secondary_bus = pci_read8(bus, slot, func, 0x19);
        if (secondary_bus != 0 && secondary_bus != bus) {
            pci_scan_bus(secondary_bus);
        }
    }
}

static void pci_scan_device(uint8_t bus, uint8_t slot) {
    uint16_t vendor = pci_read16(bus, slot, 0, PCI_VENDOR_ID);
    if (vendor == 0xFFFF) return;

    pci_check_function(bus, slot, 0);

    uint8_t header_type = pci_read8(bus, slot, 0, PCI_HEADER_TYPE);
    if (header_type & 0x80) {
        for (uint8_t func = 1; func < 8; func++) {
            if (pci_read16(bus, slot, func, PCI_VENDOR_ID) != 0xFFFF) {
                pci_check_function(bus, slot, func);
            }
        }
    }
}

static void pci_scan_bus(uint8_t bus) {
    if (bus_is_scanned(bus)) return;
    bus_mark_scanned(bus);

    for (uint8_t slot = 0; slot < 32; slot++) {
        pci_scan_device(bus, slot);
    }
}

void pci_init(void) {
    spinlock_init(&pci_lock);
    pci_device_count = 0;

    for (int i = 0; i < 8; i++) {
        scanned_buses[i] = 0;
    }

    uint8_t header_type = pci_read8(0, 0, 0, PCI_HEADER_TYPE);
    if ((header_type & 0x80) == 0) {
        pci_scan_bus(0);
    } else {
        for (uint8_t func = 0; func < 8; func++) {
            if (pci_read16(0, 0, func, PCI_VENDOR_ID) == 0xFFFF) break;
            pci_scan_bus(func);
        }
    }
}

void pci_enable_bus_mastering(pci_device_t *dev) {
    if (!dev) return;
    uint16_t cmd = pci_read16(dev->bus, dev->slot, dev->func, PCI_COMMAND);
    cmd |= PCI_CMD_BUS_MASTER;
    pci_write16(dev->bus, dev->slot, dev->func, PCI_COMMAND, cmd);
}

pci_device_t *pci_find_class(uint8_t class_code, uint8_t subclass) {
    for (size_t i = 0; i < pci_device_count; i++) {
        if (pci_devices[i].class_code == class_code &&
            pci_devices[i].subclass == subclass) {
            return &pci_devices[i];
        }
    }
    return NULL;
}

pci_device_t *pci_find_device(uint16_t vendor_id, uint16_t device_id) {
    for (size_t i = 0; i < pci_device_count; i++) {
        if (pci_devices[i].vendor_id == vendor_id &&
            pci_devices[i].device_id == device_id) {
            return &pci_devices[i];
        }
    }
    return NULL;
}

size_t pci_get_device_count(void) {
    return pci_device_count;
}

pci_device_t *pci_get_device(size_t index) {
    if (index >= pci_device_count) return NULL;
    return &pci_devices[index];
}

uint32_t pci_get_bar_size(pci_device_t *dev, int bar_idx) {
    if (!dev || bar_idx < 0 || bar_idx > 5) return 0;

    uint8_t offset = PCI_BAR0 + bar_idx * 4;
    uint32_t orig = pci_read32(dev->bus, dev->slot, dev->func, offset);

    pci_write32(dev->bus, dev->slot, dev->func, offset, 0xFFFFFFFF);
    uint32_t size_mask = pci_read32(dev->bus, dev->slot, dev->func, offset);
    pci_write32(dev->bus, dev->slot, dev->func, offset, orig);

    if (size_mask == 0 || size_mask == 0xFFFFFFFF) return 0;

    if (orig & 1) {
        return ~(size_mask & ~0x3U) + 1;
    } else {
        return ~(size_mask & ~0xFU) + 1;
    }
}
