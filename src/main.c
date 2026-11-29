#include "uart.h"
#include "screen.h"
#include "config.h"
#include "earlyfb.h"
#include "multiboot2.h"
#include "pmm.h"
#include "vmm.h"
#include "gdt.h"
#include "idt.h"
#include "pic.h"
#include "pit.h"
#include "task.h"
#include "heap.h"
#include "fb.h"
#include "pci.h"
#include "drivelayer.h"
#include "string.h"
#include "cmdline.h"
#include "fs/fat.h"
#include "ahci.h"
#include "ide.h"
#include "part.h"
#include "ps2.h"
#include "wm.h"
#include <stdbool.h>
#define KERNEL_HEAP_START 0xD0000000
#define KERNEL_HEAP_INIT_PAGES 16
fat_fs_t *root_fs = NULL;
const char *kernel_cmdline = "";
uintptr_t mb2;
uint8_t *fb_addr;
uint32_t fb_width;
uint32_t fb_height;
uint8_t fb_bpp;
uint32_t fb_pitch;
struct multiboot_tag_mmap *mmap_tag;
extern const uint8_t logo_qoi_start[];
extern const uint8_t logo_qoi_end[];
bool fb_bgr;
typedef struct {
    uint8_t *base;
} ramdisk_priv_t;

typedef struct {
    uint32_t start;
    uint32_t end;
    char cmdline[32];
} mb2_mod_info_t;
char bootfrom[16];
static mb2_mod_info_t saved_mods[10];
static int saved_mods_count = 0;

static int ramdisk_read(block_device_t *dev, uint64_t lba, uint32_t count, void *buf) {
    ramdisk_priv_t *priv = (ramdisk_priv_t *)dev->priv;
    size_t offset = (size_t)(lba * dev->sector_size);
    size_t bytes  = (size_t)(count * dev->sector_size);

    memcpy(buf, priv->base + offset, bytes);
    return 0;
}

static int ramdisk_write(block_device_t *dev, uint64_t lba, uint32_t count, const void *buf) {
    ramdisk_priv_t *priv = (ramdisk_priv_t *)dev->priv;
    size_t offset = (size_t)(lba * dev->sector_size);
    size_t bytes  = (size_t)(count * dev->sector_size);

    memcpy(priv->base + offset, buf, bytes);
    return 0;
}

static const block_ops_t ramdisk_ops = {
    .read  = ramdisk_read,
    .write = ramdisk_write,
    .flush = NULL
};

int ramdisk_create(const char *name, void *addr, size_t size_bytes) {
    if (!name || !addr || size_bytes < 512) return -1;

    block_device_t *dev = (block_device_t *)kmalloc(sizeof(block_device_t));
    ramdisk_priv_t *priv = (ramdisk_priv_t *)kmalloc(sizeof(ramdisk_priv_t));
    if (!dev || !priv) return -2;

    memset(dev, 0, sizeof(block_device_t));
    strncpy(dev->name, name, sizeof(dev->name) - 1);

    priv->base         = (uint8_t *)addr;
    dev->sector_size   = 512;
    dev->total_sectors = size_bytes / 512;
    dev->read_only     = false;
    dev->ops           = &ramdisk_ops;
    dev->priv          = priv;

    drivelayer_register(dev);

    return 0;
}
void pcisetupdev(pci_device_t *dev) {
    if (dev->class_code == 0x01 && dev->subclass == 0x06) {
        printf("ahci: найден SATA AHCI контроллер [%x:%x]\n", dev->vendor_id, dev->device_id);
        ahci_init(dev);
    } else if (dev->class_code == 0x01 && dev->subclass == 0x01) {
        printf("ide: найден IDE контроллер [%x:%x]\n", dev->vendor_id, dev->device_id);
        ide_init(dev);
    }
}

void pcidevsetup(pci_device_t *dev) {
    pcisetupdev(dev);
}
void kmain(uint32_t magic, uint32_t addr) {
	serial_init();
	printf("ядро:\nядро:  ХУЕСОС версии %s\nядро:\n", CONF_VERSION);
	mb2 = addr;
	uint32_t mb2size = *(uint32_t *)addr;
	printf("mb2: размер структуры: %u байт\n", mb2size);
	struct multiboot_tag *tag = (struct multiboot_tag *)(addr + 8);
	printf("mb2: теги:\n");
	char devchars = '0';
	while (tag->type != MULTIBOOT_TAG_TYPE_END) {
		switch (tag->type) {
			case MULTIBOOT_TAG_TYPE_CMDLINE: {
			    struct multiboot_tag_string *t = (struct multiboot_tag_string *)tag;
			    printf("mb2:  командная строка: '%s'\n", t->string);
			    kernel_cmdline = ((struct multiboot_tag_string *)tag)->string;
			    break;
			}
			case MULTIBOOT_TAG_TYPE_BOOT_LOADER_NAME: {
			    struct multiboot_tag_string *t = (struct multiboot_tag_string *)tag;
			    printf("mb2:  загрузчик: '%s'\n", t->string);
			    break;
			}
			case MULTIBOOT_TAG_TYPE_BASIC_MEMINFO: {
			    struct multiboot_tag_basic_meminfo *t = (struct multiboot_tag_basic_meminfo *)tag;
			    printf("mb2:  память bios: нижняя %u кб  верхняя %u кб\n",
			           t->mem_lower, t->mem_upper);
			    break;
			}
			case MULTIBOOT_TAG_TYPE_MODULE: {
			    struct multiboot_tag_module *t = (struct multiboot_tag_module *)tag;
			    printf("mb2:  модуль [0x%x - 0x%x]: '%s' (%u байт)\n",
			           t->mod_start, t->mod_end, t->cmdline, t->mod_end - t->mod_start);
			    if (saved_mods_count < 10) {
			        saved_mods[saved_mods_count].start = t->mod_start;
			        saved_mods[saved_mods_count].end   = t->mod_end;
			        saved_mods_count++;
			    }
			    
			    break;
			}
			case MULTIBOOT_TAG_TYPE_MMAP: {
			    struct multiboot_tag_mmap *t = (struct multiboot_tag_mmap *)tag;
			    printf("mb2:  !!! карта памяти\n", t->entry_size);
			    uint8_t *end_of_mmap = (uint8_t *)tag + tag->size;
			    for (uint8_t *entry_ptr = (uint8_t *)t->entries;
			         entry_ptr < end_of_mmap;
			         entry_ptr += t->entry_size) {
			        struct multiboot_mmap_entry *entry = (struct multiboot_mmap_entry *)entry_ptr;
			        const char *type_str = "неизвестно";
			        switch (entry->type) {
			            case MULTIBOOT_MEMORY_AVAILABLE:        type_str = "доступная"; break;
			            case MULTIBOOT_MEMORY_RESERVED:         type_str = "резервированная"; break;
			            case MULTIBOOT_MEMORY_ACPI_RECLAIMABLE: type_str = "ACPI"; break;
			            case MULTIBOOT_MEMORY_NVS:              type_str = "NVS"; break;
			            case MULTIBOOT_MEMORY_BADRAM:           type_str = "битая ОЗУ"; break;
			        }
			        printf("mb2:   база: 0x%llx, длина: 0x%llx [%s]\n",
			               entry->addr, entry->len, type_str);
			    }
			    printf("mb2:  !!! конец карты памяти\n", t->entry_size);
			    mmap_tag = (struct multiboot_tag_mmap *)tag;
			    break;
			}
			case MULTIBOOT_TAG_TYPE_FRAMEBUFFER: {
			    struct multiboot_tag_framebuffer *t = (struct multiboot_tag_framebuffer *)tag;
			    
			    printf("mb2:  фреймбуфер: %ux%ux%u, pitch: %u, указатель: 0x%llx ",
			           t->common.framebuffer_width,
			           t->common.framebuffer_height,
			           t->common.framebuffer_bpp,
			           t->common.framebuffer_pitch,
			           t->common.framebuffer_addr);
			    if (t->common.framebuffer_type == MULTIBOOT_FRAMEBUFFER_TYPE_RGB) {
			        printf("RGB: R(%u:%u) G(%u:%u) B(%u:%u)\n",
			               t->framebuffer_red_field_position, t->framebuffer_red_mask_size,
			               t->framebuffer_green_field_position, t->framebuffer_green_mask_size,
			               t->framebuffer_blue_field_position, t->framebuffer_blue_mask_size);
			    } else if (t->common.framebuffer_type == MULTIBOOT_FRAMEBUFFER_TYPE_EGA_TEXT) {
			        printf("стандартный EGA\n");
			    }
			    fb_addr = (uint8_t *)(uintptr_t)t->common.framebuffer_addr;;
			    fb_width = t->common.framebuffer_width;
			    fb_height = t->common.framebuffer_height;
			    fb_pitch = t->common.framebuffer_pitch;
			    fb_bpp = t->common.framebuffer_bpp;
			    fb_bgr = (t->framebuffer_red_field_position == 0);
			    break;
			}
			default:
				printf("mb2:  неизвестный тег %d\n", tag->type);
				break;
		}
		tag = (struct multiboot_tag *)((uint8_t *)tag + ((tag->size + 7) & ~7));
	}
	printf("mb2: конец карты памяти\n");
	size_t size = (size_t)(logo_qoi_end - logo_qoi_start);
	earlyfb_draw_qoi(logo_qoi_start, size, fb_width / 2 - 160, fb_height / 2 - 100);
	gdt_init();
	idt_init();
	pic_remap();
	pit_init(1000);
	__asm__ volatile ("sti");
	ps2_init();
	pmm_init(mmap_tag, mb2, mb2size);
	vmm_init();
	heap_init(KERNEL_HEAP_START, KERNEL_HEAP_INIT_PAGES);
	for (int i = 0; i < saved_mods_count; i++) {
        uint32_t phys_start = saved_mods[i].start;
        uint32_t phys_end   = saved_mods[i].end;

        if (phys_end <= phys_start) continue;
        size_t size = phys_end - phys_start;

        char name[16] = "ram0";
        name[3] = '0' + i;

        void *virt_addr = (void *)(uintptr_t)phys_start;

        int res = ramdisk_create(name, virt_addr, size);
        if (res != 0) printf("ошибка рамдиска... %d\n", res);
    }
	task_init();
	fb_init();
	fb_draw_qoi(logo_qoi_start, size, fb_width / 2 - 160, fb_height / 2 - 100);
	pci_init();
	size_t count = pci_get_device_count();
	for (size_t i = 0; i < count; i++) {
	    pci_device_t *dev = pci_get_device(i);
	    printf("pci: девайс %d на %x:%x.%x [%x:%x]\n", i, dev->bus, dev->slot, dev->func, dev->vendor_id, dev->device_id);
	    pcisetupdev(dev);
	}
	part_init();
	bool wehavebootfrom = cmdline_get(kernel_cmdline, "bootfrom", bootfrom, 16);
	if (!wehavebootfrom) {
		printf("не указано откуда загружаться!\n");
		fb_draw_string(0, 0, "не указано откуда загружаться!", 0xFF5555, 0, true);
		fb_swap();
		while (1);
	} else {
		printf("указано загружаться с %s\n", bootfrom);
		block_device_t *bootdev = drivelayer_find(bootfrom);
		if (bootdev) {
			root_fs = fat_mount(bootdev);
			if (!root_fs) {
				printf("на диске неверная разметка FAT\n");
				fb_draw_string(0, 0, "на диске неверная разметка FAT", 0xFF5555, 0, true);
				fb_swap();
				while (1);
			}
		} else {
			printf("%s не найден!\n", bootfrom);
		}
	}
	wm_init();
	task_create(wm_task);

	if (root_fs) {
		const char *apps[] = { "/apps/welcome.xxx" };
		for (size_t i = 0; i < sizeof(apps) / sizeof(apps[0]); i++) {
			int sz = fat_get_file_size(root_fs, apps[i]);
			if (sz > 0) {
				void *app_buf = kmalloc((size_t)sz);
				if (app_buf) {
					uint32_t out_sz = 0;
					if (fat_read_file(root_fs, apps[i], app_buf, (uint32_t)sz, &out_sz) == 0 && out_sz > 0) {
						int pid = task_spawn(app_buf, out_sz);
						printf("init: запущен %s (pid=%d)\n", apps[i], pid);
					}
					kfree(app_buf);
				}
			}
		}
	}

	for (;;) {
		__asm__ volatile ("hlt");
	}
}
