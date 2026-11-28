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
#include <stdbool.h>
#define KERNEL_HEAP_START 0xD0000000
#define KERNEL_HEAP_INIT_PAGES 16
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
void pcidevsetup(pci_device_t *dev) {
	
}
void kmain(uint32_t magic, uint32_t addr) {
	serial_init();
	printf("ядро:\nядро:  ХУЕСОС версии %s\nядро:\n", CONF_VERSION);
	mb2 = addr;
	uint32_t mb2size = *(uint32_t *)addr;
	printf("mb2: размер структуры: %u байт\n", mb2size);
	struct multiboot_tag *tag = (struct multiboot_tag *)(addr + 8);
	printf("mb2: теги:\n");
	while (tag->type != MULTIBOOT_TAG_TYPE_END) {
		switch (tag->type) {
			case MULTIBOOT_TAG_TYPE_CMDLINE: {
			    struct multiboot_tag_string *t = (struct multiboot_tag_string *)tag;
			    printf("mb2:  командная строка: '%s'\n", t->string);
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
	pmm_init(mmap_tag, mb2, mb2size);
	vmm_init();
	heap_init(KERNEL_HEAP_START, KERNEL_HEAP_INIT_PAGES);
	task_init();
	fb_init();
	fb_draw_qoi(logo_qoi_start, size, fb_width / 2 - 160, fb_height / 2 - 100);
	pci_init();
	size_t count = pci_get_device_count();
	for (size_t i = 0; i < count; i++) {
	    pci_device_t *dev = pci_get_device(i);
	    printf("pci: девайс %d на %x:%x.%x [%x:%x]\n", i, dev->bus, dev->slot, dev->func, dev->vendor_id, dev->device_id);
	    pcidevsetup(dev);
	}
	fb_clear(0,0,0);
	fb_swap();
	while (1);
}
