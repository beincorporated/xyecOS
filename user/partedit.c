#include "libgui.h"
#include "uutil.h"

#define WIN_W 660
#define WIN_H 440

#define MAX_DISKS       24
#define VISIBLE_DISKS   13
#define DISK_ROW_H      26
#define MAX_SECTOR_SIZE 4096
#define MAX_GPT_SHOW    7

typedef struct __attribute__((packed)) {
    uint8_t  boot_indicator;
    uint8_t  start_chs[3];
    uint8_t  part_type;
    uint8_t  end_chs[3];
    uint32_t start_lba;
    uint32_t sector_count;
} mbr_entry_t;

typedef struct __attribute__((packed)) {
    uint8_t     bootstrap[446];
    mbr_entry_t entries[4];
    uint16_t    signature;
} mbr_sector_t;

typedef struct __attribute__((packed)) {
    uint8_t  signature[8];
    uint32_t revision;
    uint32_t header_size;
    uint32_t header_crc32;
    uint32_t reserved;
    uint64_t current_lba;
    uint64_t backup_lba;
    uint64_t first_usable_lba;
    uint64_t last_usable_lba;
    uint8_t  disk_guid[16];
    uint64_t partition_entries_lba;
    uint32_t num_partition_entries;
    uint32_t sizeof_partition_entry;
    uint32_t partition_entries_crc32;
} gpt_header_t;

typedef struct __attribute__((packed)) {
    uint8_t  type_guid[16];
    uint8_t  unique_partition_guid[16];
    uint64_t starting_lba;
    uint64_t ending_lba;
    uint64_t attributes;
    uint16_t partition_name[36];
} gpt_entry_t;

typedef struct {
    uint32_t index;
    uint64_t start_lba;
    uint64_t end_lba;
    uint8_t  type_b0;
    uint8_t  type_b1;
} gpt_view_item_t;

static disk_info_t g_disks[MAX_DISKS];
static int g_disk_count = 0;
static int g_sel_disk = -1;
static int g_disk_scroll = 0;
static char g_root_dev[16] = "";

static uint8_t g_lba0[MAX_SECTOR_SIZE];
static uint8_t g_mbr_edit[512];
static bool g_has_lba0 = false;
static bool g_has_mbr_sig = false;
static bool g_has_gpt = false;
static bool g_mbr_dirty = false;
static bool g_confirm_root_write = false;
static int g_sel_slot = 0;

static gpt_header_t g_gpt_hdr;
static gpt_view_item_t g_gpt_items[MAX_GPT_SHOW];
static int g_gpt_item_count = 0;

static bool g_hex_view = false;
static uint64_t g_hex_lba = 0;
static uint32_t g_hex_off = 0;
static uint8_t g_hex_buf[MAX_SECTOR_SIZE];
static bool g_has_hex = false;

static char g_status[80] = "Выберите диск для просмотра или правки MBR.";

static const uint8_t mbr_types[] = { 0x0C, 0x06, 0x0B, 0x83, 0x07, 0xEE };

static const char *mbr_type_name(uint8_t t) {
    switch (t) {
        case 0x00: return "Пусто";
        case 0x01: return "FAT12";
        case 0x04: return "FAT16<32";
        case 0x05: return "Расшир";
        case 0x06: return "FAT16";
        case 0x07: return "NTFS/exF";
        case 0x0B: return "FAT32";
        case 0x0C: return "FAT32LBA";
        case 0x0E: return "FAT16LBA";
        case 0x0F: return "РасшLBA";
        case 0x82: return "LinuxСвп";
        case 0x83: return "Linux";
        case 0xEE: return "GPTЗащ";
        default:   return "Другое";
    }
}

static void set_status_err(const char *msg, int err) {
    size_t pos = 0;
    u_buf_reset(g_status, sizeof(g_status), &pos);
    u_buf_str(g_status, sizeof(g_status), &pos, msg);
    u_buf_str(g_status, sizeof(g_status), &pos, " (код ");
    u_buf_i32(g_status, sizeof(g_status), &pos, err);
    u_buf_str(g_status, sizeof(g_status), &pos, ")");
}

static void load_hex_sector(uint64_t lba) {
    g_has_hex = false;
    if (g_sel_disk < 0 || g_sel_disk >= g_disk_count) return;
    const disk_info_t *d = &g_disks[g_sel_disk];
    if (d->sector_size == 0 || d->sector_size > MAX_SECTOR_SIZE) return;
    if (lba >= d->total_sectors) lba = d->total_sectors > 0 ? d->total_sectors - 1 : 0;

    g_hex_lba = lba;
    g_hex_off = 0;
    int r = sys_disk_read(d->name, g_hex_lba, 1, g_hex_buf);
    if (r == 0) {
        g_has_hex = true;
    } else {
        set_status_err("Ошибка чтения диска", r);
    }
}

static void probe_gpt_tables(const disk_info_t *d) {
    g_has_gpt = false;
    g_gpt_item_count = 0;
    if (d->is_partition || d->sector_size < 512 || d->sector_size > MAX_SECTOR_SIZE || d->total_sectors < 34) {
        return;
    }

    uint8_t sec[MAX_SECTOR_SIZE];
    if (sys_disk_read(d->name, 1, 1, sec) != 0) return;

    const gpt_header_t *hdr = (const gpt_header_t *)sec;
    if (memcmp(hdr->signature, "EFI PART", 8) != 0) return;

    g_has_gpt = true;
    g_gpt_hdr = *hdr;

    if (hdr->sizeof_partition_entry < sizeof(gpt_entry_t) || hdr->num_partition_entries == 0) return;
    uint32_t per_sec = d->sector_size / hdr->sizeof_partition_entry;
    if (per_sec == 0) return;

    uint32_t max_secs = (hdr->num_partition_entries + per_sec - 1) / per_sec;
    if (max_secs > 32) max_secs = 32;

    uint32_t idx = 1;
    for (uint32_t s = 0; s < max_secs && g_gpt_item_count < MAX_GPT_SHOW; s++) {
        if (hdr->partition_entries_lba + s >= d->total_sectors) break;
        if (sys_disk_read(d->name, hdr->partition_entries_lba + s, 1, sec) != 0) break;

        for (uint32_t i = 0; i < per_sec && g_gpt_item_count < MAX_GPT_SHOW; i++, idx++) {
            const gpt_entry_t *e = (const gpt_entry_t *)(sec + i * hdr->sizeof_partition_entry);
            bool empty = true;
            for (int b = 0; b < 16; b++) {
                if (e->type_guid[b] != 0) {
                    empty = false;
                    break;
                }
            }
            if (!empty && e->starting_lba <= e->ending_lba) {
                gpt_view_item_t *it = &g_gpt_items[g_gpt_item_count++];
                it->index = idx;
                it->start_lba = e->starting_lba;
                it->end_lba = e->ending_lba;
                it->type_b0 = e->type_guid[0];
                it->type_b1 = e->type_guid[1];
            }
        }
    }
}

static void load_selected_disk(void) {
    g_has_lba0 = false;
    g_has_mbr_sig = false;
    g_has_gpt = false;
    g_gpt_item_count = 0;
    g_mbr_dirty = false;
    g_confirm_root_write = false;
    memset(g_mbr_edit, 0, sizeof(g_mbr_edit));

    if (g_sel_disk < 0 || g_sel_disk >= g_disk_count) return;
    const disk_info_t *d = &g_disks[g_sel_disk];
    if (d->sector_size == 0 || d->sector_size > MAX_SECTOR_SIZE || d->total_sectors == 0) {
        strcpy(g_status, "Неподдерживаемая геометрия диска.");
        return;
    }

    int r = sys_disk_read(d->name, 0, 1, g_lba0);
    if (r != 0) {
        set_status_err("Ошибка чтения LBA 0", r);
        return;
    }

    g_has_lba0 = true;
    memcpy(g_mbr_edit, g_lba0, 512);

    const mbr_sector_t *mbr = (const mbr_sector_t *)g_mbr_edit;
    g_has_mbr_sig = (mbr->signature == 0xAA55);
    probe_gpt_tables(d);

    g_hex_lba = 0;
    g_hex_off = 0;
    memcpy(g_hex_buf, g_lba0, d->sector_size);
    g_has_hex = true;

    size_t pos = 0;
    u_buf_reset(g_status, sizeof(g_status), &pos);
    u_buf_str(g_status, sizeof(g_status), &pos, "Загружено ");
    u_buf_str(g_status, sizeof(g_status), &pos, d->name);
    u_buf_str(g_status, sizeof(g_status), &pos, " (");
    u_buf_u32(g_status, sizeof(g_status), &pos, d->sector_size);
    u_buf_str(g_status, sizeof(g_status), &pos, " Б/сек)");
}

static void refresh_disks(const char *prefer_name) {
    fs_info_t fi;
    if (sys_fs_info(&fi) == 0) {
        strncpy(g_root_dev, fi.dev_name, sizeof(g_root_dev) - 1);
        g_root_dev[sizeof(g_root_dev) - 1] = '\0';
    }

    int total = sys_disk_count();
    if (total < 0) total = 0;
    if (total > MAX_DISKS) total = MAX_DISKS;

    g_disk_count = 0;
    for (int i = 0; i < total; i++) {
        if (sys_disk_get_info((uint32_t)i, &g_disks[g_disk_count]) == 0) {
            g_disk_count++;
        }
    }

    int next_sel = (g_disk_count > 0) ? 0 : -1;
    if (prefer_name && prefer_name[0]) {
        for (int i = 0; i < g_disk_count; i++) {
            if (strcmp(g_disks[i].name, prefer_name) == 0) {
                next_sel = i;
                break;
            }
        }
    }
    g_sel_disk = next_sel;
    if (g_sel_disk >= 0 && g_sel_disk < g_disk_scroll) g_disk_scroll = g_sel_disk;
    if (g_sel_disk >= g_disk_scroll + VISIBLE_DISKS) g_disk_scroll = g_sel_disk - VISIBLE_DISKS + 1;
    load_selected_disk();
}

static bool can_edit_mbr(void) {
    if (g_sel_disk < 0 || g_sel_disk >= g_disk_count) return false;
    const disk_info_t *d = &g_disks[g_sel_disk];
    return !d->read_only && !d->is_partition && d->sector_size == 512;
}

static void do_init_mbr(void) {
    if (!can_edit_mbr()) {
        strcpy(g_status, "Выберите целый диск с записью 512 Б.");
        return;
    }
    memset(g_mbr_edit, 0, sizeof(g_mbr_edit));
    mbr_sector_t *mbr = (mbr_sector_t *)g_mbr_edit;
    mbr->signature = 0xAA55;
    g_has_mbr_sig = true;
    g_mbr_dirty = true;
    g_confirm_root_write = false;
    strcpy(g_status, "Пустая MBR создана в буфере (не сохранена).");
}

static void do_add_partition(void) {
    if (!can_edit_mbr()) {
        strcpy(g_status, "Выберите целый диск с записью 512 Б.");
        return;
    }

    const disk_info_t *d = &g_disks[g_sel_disk];
    mbr_sector_t *mbr = (mbr_sector_t *)g_mbr_edit;
    mbr->signature = 0xAA55;
    g_has_mbr_sig = true;

    int target = -1;
    if (mbr->entries[g_sel_slot].part_type == 0) {
        target = g_sel_slot;
    } else {
        for (int i = 0; i < 4; i++) {
            if (mbr->entries[i].part_type == 0) {
                target = i;
                break;
            }
        }
    }
    if (target < 0) {
        strcpy(g_status, "Все 4 слота MBR заняты.");
        return;
    }

    uint64_t align = (d->total_sectors > 4096) ? 2048 : 1;
    uint64_t next_lba = align;
    for (int i = 0; i < 4; i++) {
        if (mbr->entries[i].part_type != 0 && mbr->entries[i].sector_count > 0) {
            uint64_t end = (uint64_t)mbr->entries[i].start_lba + mbr->entries[i].sector_count;
            if (end > next_lba) next_lba = end;
        }
    }
    if (align > 1 && (next_lba % align) != 0) {
        next_lba = ((next_lba + align - 1) / align) * align;
    }

    if (next_lba >= d->total_sectors) {
        strcpy(g_status, "На диске нет свободных секторов.");
        return;
    }

    uint64_t count = d->total_sectors - next_lba;
    if (count > 0xFFFFFFFFULL) count = 0xFFFFFFFFULL;

    mbr_entry_t *e = &mbr->entries[target];
    memset(e, 0, sizeof(*e));
    e->boot_indicator = (target == 0) ? 0x80 : 0x00;
    e->part_type = (count < 65536ULL) ? 0x06 : 0x0C;
    e->start_chs[0] = 0xFE; e->start_chs[1] = 0xFF; e->start_chs[2] = 0xFF;
    e->end_chs[0] = 0xFE;   e->end_chs[1] = 0xFF;   e->end_chs[2] = 0xFF;
    e->start_lba = (uint32_t)next_lba;
    e->sector_count = (uint32_t)count;

    g_sel_slot = target;
    g_mbr_dirty = true;
    g_confirm_root_write = false;
    strcpy(g_status, "Раздел добавлен в буфер (нажмите Запись).");
}

static void do_cycle_type(void) {
    if (!can_edit_mbr()) return;
    mbr_sector_t *mbr = (mbr_sector_t *)g_mbr_edit;
    mbr_entry_t *e = &mbr->entries[g_sel_slot];
    if (e->part_type == 0) {
        strcpy(g_status, "Выбранный слот пуст.");
        return;
    }
    int num_types = (int)(sizeof(mbr_types) / sizeof(mbr_types[0]));
    int idx = 0;
    for (int i = 0; i < num_types; i++) {
        if (mbr_types[i] == e->part_type) {
            idx = (i + 1) % num_types;
            break;
        }
    }
    e->part_type = mbr_types[idx];
    g_mbr_dirty = true;
    g_confirm_root_write = false;
    strcpy(g_status, "Тип раздела изменён (не сохранён).");
}

static void do_toggle_boot(void) {
    if (!can_edit_mbr()) return;
    mbr_sector_t *mbr = (mbr_sector_t *)g_mbr_edit;
    mbr_entry_t *e = &mbr->entries[g_sel_slot];
    if (e->part_type == 0) {
        strcpy(g_status, "Выбранный слот пуст.");
        return;
    }
    e->boot_indicator = (e->boot_indicator == 0x80) ? 0x00 : 0x80;
    g_mbr_dirty = true;
    g_confirm_root_write = false;
    strcpy(g_status, "Флаг загрузки изменён (не сохранён).");
}

static void do_delete_slot(void) {
    if (!can_edit_mbr()) return;
    mbr_sector_t *mbr = (mbr_sector_t *)g_mbr_edit;
    memset(&mbr->entries[g_sel_slot], 0, sizeof(mbr_entry_t));
    g_mbr_dirty = true;
    g_confirm_root_write = false;
    strcpy(g_status, "Слот очищен в буфере (не сохранено).");
}

static void do_write_mbr(void) {
    if (!can_edit_mbr()) {
        strcpy(g_status, "Диск доступен только для чтения или это раздел.");
        return;
    }
    const disk_info_t *d = &g_disks[g_sel_disk];
    if (g_root_dev[0] && strcmp(d->name, g_root_dev) == 0 && !g_confirm_root_write) {
        g_confirm_root_write = true;
        strcpy(g_status, "ВНИМАНИЕ: корневой диск! Нажмите Запись ещё раз.");
        return;
    }
    g_confirm_root_write = false;

    int r = sys_disk_write(d->name, 0, 1, g_mbr_edit);
    if (r != 0) {
        set_status_err("Ошибка записи диска", r);
        return;
    }
    sys_disk_flush(d->name);
    int rescan_r = sys_disk_rescan(d->name);

    char name_copy[16];
    strcpy(name_copy, d->name);
    refresh_disks(name_copy);

    size_t pos = 0;
    u_buf_reset(g_status, sizeof(g_status), &pos);
    if (rescan_r == 0) {
        u_buf_str(g_status, sizeof(g_status), &pos, "MBR записана, пересканировано: ");
        u_buf_str(g_status, sizeof(g_status), &pos, name_copy);
    } else {
        u_buf_str(g_status, sizeof(g_status), &pos, "MBR записана на ");
        u_buf_str(g_status, sizeof(g_status), &pos, name_copy);
        u_buf_str(g_status, sizeof(g_status), &pos, " (перескан=");
        u_buf_i32(g_status, sizeof(g_status), &pos, rescan_r);
        u_buf_str(g_status, sizeof(g_status), &pos, ")");
    }
}

static void render_table_view(gui_window_t *win, const disk_info_t *d) {
    const mbr_sector_t *mbr = (const mbr_sector_t *)g_mbr_edit;

    gui_draw_text(win, 214, 96, "№  Акт Тип      Начало     Секторов   Размер", 0xFF90CAF9, 1);
    gui_fill_rect(win, 210, 108, 438, 1, 0xFF2F4154);

    for (int i = 0; i < 4; i++) {
        int32_t ry = 112 + i * 26;
        if (i == g_sel_slot) {
            gui_fill_rect(win, 208, ry, 442, 24, 0xFF284B73);
        } else {
            gui_fill_rect(win, 208, ry, 442, 24, 0xFF1A232E);
        }

        const mbr_entry_t *e = &mbr->entries[i];
        char row[64];
        size_t p = 0;
        u_buf_reset(row, sizeof(row), &p);
        u_buf_i32(row, sizeof(row), &p, i + 1);
        u_buf_str(row, sizeof(row), &p, "  ");
        u_buf_char(row, sizeof(row), &p, (e->boot_indicator == 0x80) ? '*' : '-');
        u_buf_str(row, sizeof(row), &p, "  ");

        if (e->part_type == 0) {
            u_buf_str(row, sizeof(row), &p, "00 Пусто");
            gui_draw_text(win, 214, ry + 8, row, 0xFF78909C, 1);
        } else {
            u_buf_hex(row, sizeof(row), &p, e->part_type, 2);
            u_buf_char(row, sizeof(row), &p, ' ');
            const char *tn = mbr_type_name(e->part_type);
            u_buf_str(row, sizeof(row), &p, tn);
            while (p < 18) u_buf_char(row, sizeof(row), &p, ' ');
            u_buf_u32(row, sizeof(row), &p, e->start_lba);
            while (p < 29) u_buf_char(row, sizeof(row), &p, ' ');
            u_buf_u32(row, sizeof(row), &p, e->sector_count);
            while (p < 40) u_buf_char(row, sizeof(row), &p, ' ');
            u_buf_bytes_human(row, sizeof(row), &p, (uint64_t)e->sector_count * d->sector_size);
            gui_draw_text(win, 214, ry + 8, row, 0xFFECEFF1, 1);
        }
    }

    gui_fill_rect(win, 210, 224, 438, 1, 0xFF2F4154);

    if (g_has_gpt) {
        char gh[80];
        size_t p = 0;
        u_buf_reset(gh, sizeof(gh), &p);
        u_buf_str(gh, sizeof(gh), &p, "GPT: доступные LBA ");
        u_buf_u32(gh, sizeof(gh), &p, (uint32_t)g_gpt_hdr.first_usable_lba);
        u_buf_str(gh, sizeof(gh), &p, "..");
        u_buf_u32(gh, sizeof(gh), &p, (uint32_t)g_gpt_hdr.last_usable_lba);
        gui_draw_text(win, 214, 232, gh, 0xFF81C784, 1);

        for (int i = 0; i < g_gpt_item_count; i++) {
            const gpt_view_item_t *it = &g_gpt_items[i];
            p = 0;
            u_buf_reset(gh, sizeof(gh), &p);
            u_buf_str(gh, sizeof(gh), &p, "GPT №");
            u_buf_u32(gh, sizeof(gh), &p, it->index);
            u_buf_str(gh, sizeof(gh), &p, "  LBA ");
            u_buf_u32(gh, sizeof(gh), &p, (uint32_t)it->start_lba);
            u_buf_str(gh, sizeof(gh), &p, "..");
            u_buf_u32(gh, sizeof(gh), &p, (uint32_t)it->end_lba);
            u_buf_str(gh, sizeof(gh), &p, " (");
            u_buf_bytes_human(gh, sizeof(gh), &p, (it->end_lba - it->start_lba + 1) * d->sector_size);
            u_buf_str(gh, sizeof(gh), &p, ")");
            gui_draw_text(win, 214, 250 + i * 18, gh, 0xFFCFD8DC, 1);
        }
    } else if (d->is_partition) {
        gui_draw_text(win, 214, 238, "Это виртуальный раздел.", 0xFFB0BEC5, 1);
        gui_draw_text(win, 214, 254, "Выберите родительский диск для правки MBR.", 0xFF78909C, 1);
        gui_draw_text(win, 214, 270, "Кнопка Шест - просмотр секторов.", 0xFF78909C, 1);
    } else {
        gui_draw_text(win, 214, 238, "Действия с MBR:", 0xFF90CAF9, 1);
        gui_draw_text(win, 214, 256, "Созд.MBR: пустая таблица 0xAA55", 0xFFB0BEC5, 1);
        gui_draw_text(win, 214, 272, "Добавить: выделить раздел в слоте", 0xFFB0BEC5, 1);
        gui_draw_text(win, 214, 288, "Тип/Загруз: тип и флаг активности", 0xFFB0BEC5, 1);
        gui_draw_text(win, 214, 304, "Запись: сохранить LBA 0 и пересканировать", 0xFFB0BEC5, 1);
        if (g_root_dev[0] && strcmp(d->name, g_root_dev) == 0) {
            gui_draw_text(win, 214, 330, "ВНИМАНИЕ: корневой диск (защищён).", 0xFFFFCA28, 1);
        }
    }
}

static void render_hex_view(gui_window_t *win, const disk_info_t *d) {
    char hdr[48];
    size_t p = 0;
    u_buf_reset(hdr, sizeof(hdr), &p);
    u_buf_str(hdr, sizeof(hdr), &p, "LBA ");
    u_buf_u32(hdr, sizeof(hdr), &p, (uint32_t)g_hex_lba);
    u_buf_str(hdr, sizeof(hdr), &p, "  Off 0x");
    u_buf_hex(hdr, sizeof(hdr), &p, g_hex_off, 3);
    gui_draw_text(win, 214, 100, hdr, 0xFF90CAF9, 1);

    gui_draw_button(win, 434, 94, 28, 20, "0",   0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win, 466, 94, 32, 20, "-1",  0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win, 502, 94, 32, 20, "+1",  0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win, 538, 94, 38, 20, "+16", 0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win, 582, 94, 30, 20, "^",   0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win, 616, 94, 30, 20, "v",   0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);

    gui_fill_rect(win, 210, 118, 438, 1, 0xFF2F4154);

    if (!g_has_hex) {
        gui_draw_text(win, 214, 130, "Нет данных сектора.", 0xFFEF5350, 1);
        return;
    }

    for (int row = 0; row < 18; row++) {
        uint32_t off = g_hex_off + (uint32_t)row * 8;
        if (off >= d->sector_size) break;

        char line[52];
        p = 0;
        u_buf_reset(line, sizeof(line), &p);
        u_buf_hex(line, sizeof(line), &p, off, 4);
        u_buf_str(line, sizeof(line), &p, ": ");

        for (uint32_t i = 0; i < 8; i++) {
            if (off + i < d->sector_size) {
                u_buf_hex(line, sizeof(line), &p, g_hex_buf[off + i], 2);
                u_buf_char(line, sizeof(line), &p, ' ');
            } else {
                u_buf_str(line, sizeof(line), &p, "   ");
            }
        }
        u_buf_char(line, sizeof(line), &p, ' ');
        for (uint32_t i = 0; i < 8 && off + i < d->sector_size; i++) {
            uint8_t c = g_hex_buf[off + i];
            u_buf_char(line, sizeof(line), &p, (c >= 0x20 && c <= 0x7E) ? (char)c : '.');
        }
        gui_draw_text(win, 214, 126 + row * 15, line, 0xFFCFD8DC, 1);
    }
}

static void render_partedit(gui_window_t *win) {
    gui_clear(win, 0xFF1A222D);

    /* Toolbar */
    gui_fill_rect(win, 0, 0, WIN_W, 34, 0xFF243040);
    gui_fill_rect(win, 0, 33, WIN_W, 1, 0xFF394B5E);

    gui_draw_button(win,   6, 6, 42, 22, "Обнов",     0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win,  54, 6, 60, 22, "Скан",  0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win, 120, 6, 68, 22, "Созд.MBR", 0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win, 194, 6, 44, 22, "+Разд",     0xFF254B36, 0xFF66BB6A, 0xFFE8F5E9);
    gui_draw_button(win, 244, 6, 48, 22, "Тип",    0xFF2D5F9A, 0xFF64B5F6, 0xFFFFFFFF);
    gui_draw_button(win, 298, 6, 48, 22, "Загруз",    0xFF2D5F9A, 0xFF64B5F6, 0xFFFFFFFF);
    gui_draw_button(win, 352, 6, 42, 22, "Удал.",     0xFF4A2528, 0xFFEF5350, 0xFFFFCDD2);
    gui_draw_button(win, 400, 6, 56, 22, "Запись",
                    g_mbr_dirty ? 0xFF8C4A12 : 0xFF2A394A,
                    g_mbr_dirty ? 0xFFFFB74D : 0xFF546E7A,
                    0xFFFFFFFF);
    gui_draw_button(win, 462, 6, 68, 22, g_hex_view ? "Таблица" : "Шест.", 0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);

    /* Left Pane: Disks */
    gui_fill_rect(win, 6, 40, 190, 370, 0xFF161E28);
    gui_draw_rect(win, 6, 40, 190, 370, 0xFF2F4154);
    gui_draw_text(win, 14, 48, "Блочные устройства", 0xFF90CAF9, 1);
    gui_fill_rect(win, 6, 62, 190, 1, 0xFF2F4154);

    for (int row = 0; row < VISIBLE_DISKS; row++) {
        int idx = g_disk_scroll + row;
        if (idx >= g_disk_count) break;

        const disk_info_t *d = &g_disks[idx];
        int32_t ry = 66 + row * DISK_ROW_H;
        if (idx == g_sel_disk) {
            gui_fill_rect(win, 8, ry, 186, DISK_ROW_H - 1, 0xFF284B73);
        }

        gui_draw_text(win, 14, ry + 3, d->name, 0xFFFFFFFF, 1);
        gui_draw_text(win, 164, ry + 3, d->is_partition ? "[P]" : "[D]",
                      d->is_partition ? 0xFF81C784 : 0xFFFFCA28, 1);

        char sub[28];
        size_t p = 0;
        u_buf_reset(sub, sizeof(sub), &p);
        u_buf_bytes_human(sub, sizeof(sub), &p, d->total_sectors * d->sector_size);
        u_buf_str(sub, sizeof(sub), &p, d->read_only ? " ТЧ" : " РЗ");
        if (g_root_dev[0] && strcmp(d->name, g_root_dev) == 0) {
            u_buf_str(sub, sizeof(sub), &p, " *корень");
        }
        gui_draw_text(win, 14, ry + 14, sub, 0xFF90A4AE, 1);
    }

    /* Right Pane: Details + MBR/Hex */
    gui_fill_rect(win, 204, 40, 450, 370, 0xFF161E28);
    gui_draw_rect(win, 204, 40, 450, 370, 0xFF2F4154);
    gui_fill_rect(win, 204, 88, 450, 1, 0xFF2F4154);

    if (g_sel_disk >= 0 && g_sel_disk < g_disk_count) {
        const disk_info_t *d = &g_disks[g_sel_disk];
        char hdr[80];
        size_t p = 0;
        u_buf_reset(hdr, sizeof(hdr), &p);
        u_buf_str(hdr, sizeof(hdr), &p, d->name);
        u_buf_str(hdr, sizeof(hdr), &p, " | ");
        u_buf_u32(hdr, sizeof(hdr), &p, d->sector_size);
        u_buf_str(hdr, sizeof(hdr), &p, " Б/с | ");
        u_buf_u32(hdr, sizeof(hdr), &p, (uint32_t)d->total_sectors);
        u_buf_str(hdr, sizeof(hdr), &p, " сек (");
        u_buf_bytes_human(hdr, sizeof(hdr), &p, d->total_sectors * d->sector_size);
        u_buf_str(hdr, sizeof(hdr), &p, ")");
        gui_draw_text(win, 214, 48, hdr, 0xFFFFFFFF, 1);

        p = 0;
        u_buf_reset(hdr, sizeof(hdr), &p);
        u_buf_str(hdr, sizeof(hdr), &p, d->read_only ? "ТЧ" : "РЗ");
        u_buf_str(hdr, sizeof(hdr), &p, d->is_partition ? " РАЗДЕЛ" : " ДИСК");
        u_buf_str(hdr, sizeof(hdr), &p, " | Таблица: ");
        if (g_has_gpt) u_buf_str(hdr, sizeof(hdr), &p, "GPT (EFI PART)");
        else if (g_has_mbr_sig) u_buf_str(hdr, sizeof(hdr), &p, "MBR (0xAA55)");
        else u_buf_str(hdr, sizeof(hdr), &p, "Нет/Сырой");
        if (g_mbr_dirty) u_buf_str(hdr, sizeof(hdr), &p, " [ИЗМЕНЕНО]");
        gui_draw_text(win, 214, 67, hdr, g_mbr_dirty ? 0xFFFFB74D : 0xFF81C784, 1);

        if (g_hex_view) {
            render_hex_view(win, d);
        } else {
            render_table_view(win, d);
        }
    } else {
        gui_draw_text(win, 214, 52, "Блочные устройства не найдены.", 0xFF78909C, 1);
    }

    /* Status bar */
    gui_fill_rect(win, 0, 414, WIN_W, 26, 0xFF121820);
    gui_fill_rect(win, 0, 414, WIN_W, 1, 0xFF2C3E50);
    gui_draw_text(win, 8, 423, g_status, 0xFFCFD8DC, 1);

    gui_present(win);
}

int main(void) {
    gui_window_t win;
    if (!gui_create_window(&win, 110, 72, WIN_W, WIN_H, "Редактор разделов")) {
        sys_debug_log("редактор разделов: не удалось создать окно");
        return 1;
    }

    sys_debug_log("редактор разделов: запущен");
    refresh_disks(NULL);
    render_partedit(&win);

    win_event_t evt;
    while (sys_win_wait_event((uint32_t)win.id, &evt) > 0) {
        if (evt.type == WIN_EVT_CLOSE) {
            break;
        } else if (evt.type == WIN_EVT_MOUSE_DOWN && (evt.buttons & 1)) {
            if (gui_hit_rect(evt.x, evt.y, 6, 6, 42, 22)) {
                const char *cur = (g_sel_disk >= 0) ? g_disks[g_sel_disk].name : NULL;
                refresh_disks(cur);
                render_partedit(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 54, 6, 60, 22)) {
                if (g_sel_disk >= 0 && !g_disks[g_sel_disk].is_partition) {
                    char cur[16];
                    strcpy(cur, g_disks[g_sel_disk].name);
                    int r = sys_disk_rescan(cur);
                    refresh_disks(cur);
                    if (r == 0) strcpy(g_status, "Разделы пересканированы.");
                    else set_status_err("Ошибка пересканирования", r);
                } else {
                    strcpy(g_status, "Выберите целый диск для пересканирования.");
                }
                render_partedit(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 120, 6, 68, 22)) {
                do_init_mbr();
                render_partedit(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 194, 6, 44, 22)) {
                do_add_partition();
                render_partedit(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 244, 6, 48, 22)) {
                do_cycle_type();
                render_partedit(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 298, 6, 48, 22)) {
                do_toggle_boot();
                render_partedit(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 352, 6, 42, 22)) {
                do_delete_slot();
                render_partedit(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 400, 6, 56, 22)) {
                do_write_mbr();
                render_partedit(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 462, 6, 68, 22)) {
                g_hex_view = !g_hex_view;
                if (g_hex_view && !g_has_hex) load_hex_sector(0);
                render_partedit(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 8, 66, 186, VISIBLE_DISKS * DISK_ROW_H)) {
                int row = (evt.y - 66) / DISK_ROW_H;
                int idx = g_disk_scroll + row;
                if (idx >= 0 && idx < g_disk_count && idx != g_sel_disk) {
                    g_sel_disk = idx;
                    load_selected_disk();
                    render_partedit(&win);
                }
            } else if (!g_hex_view && gui_hit_rect(evt.x, evt.y, 208, 112, 442, 4 * 26)) {
                g_sel_slot = (evt.y - 112) / 26;
                render_partedit(&win);
            } else if (g_hex_view && g_sel_disk >= 0) {
                const disk_info_t *d = &g_disks[g_sel_disk];
                if (gui_hit_rect(evt.x, evt.y, 434, 94, 28, 20)) {
                    load_hex_sector(0);
                    render_partedit(&win);
                } else if (gui_hit_rect(evt.x, evt.y, 466, 94, 32, 20)) {
                    load_hex_sector(g_hex_lba > 0 ? g_hex_lba - 1 : 0);
                    render_partedit(&win);
                } else if (gui_hit_rect(evt.x, evt.y, 502, 94, 32, 20)) {
                    load_hex_sector(g_hex_lba + 1);
                    render_partedit(&win);
                } else if (gui_hit_rect(evt.x, evt.y, 538, 94, 38, 20)) {
                    load_hex_sector(g_hex_lba + 16);
                    render_partedit(&win);
                } else if (gui_hit_rect(evt.x, evt.y, 582, 94, 30, 20)) {
                    g_hex_off = (g_hex_off >= 64) ? g_hex_off - 64 : 0;
                    render_partedit(&win);
                } else if (gui_hit_rect(evt.x, evt.y, 616, 94, 30, 20)) {
                    if (g_hex_off + 64 < d->sector_size) g_hex_off += 64;
                    render_partedit(&win);
                }
            }
        } else if (evt.type == WIN_EVT_KEY_DOWN) {
            if (evt.keycode == KEY_ESC || evt.ascii == 27) {
                break;
            } else if (evt.keycode == KEY_TAB && g_disk_count > 0) {
                g_sel_disk = (g_sel_disk + 1) % g_disk_count;
                if (g_sel_disk < g_disk_scroll) g_disk_scroll = g_sel_disk;
                if (g_sel_disk >= g_disk_scroll + VISIBLE_DISKS) g_disk_scroll = g_sel_disk - VISIBLE_DISKS + 1;
                load_selected_disk();
                render_partedit(&win);
            } else if (evt.keycode == KEY_UP) {
                if (g_hex_view) {
                    g_hex_off = (g_hex_off >= 64) ? g_hex_off - 64 : 0;
                } else if (g_sel_slot > 0) {
                    g_sel_slot--;
                }
                render_partedit(&win);
            } else if (evt.keycode == KEY_DOWN) {
                if (g_hex_view && g_sel_disk >= 0) {
                    if (g_hex_off + 64 < g_disks[g_sel_disk].sector_size) g_hex_off += 64;
                } else if (g_sel_slot < 3) {
                    g_sel_slot++;
                }
                render_partedit(&win);
            } else if (evt.keycode == KEY_LEFT && g_hex_view) {
                load_hex_sector(g_hex_lba > 0 ? g_hex_lba - 1 : 0);
                render_partedit(&win);
            } else if (evt.keycode == KEY_RIGHT && g_hex_view) {
                load_hex_sector(g_hex_lba + 1);
                render_partedit(&win);
            } else if (evt.ascii == 'i' || evt.ascii == 'I') {
                do_init_mbr();
                render_partedit(&win);
            } else if (evt.ascii == 'a' || evt.ascii == 'A') {
                do_add_partition();
                render_partedit(&win);
            } else if (evt.ascii == 't' || evt.ascii == 'T') {
                do_cycle_type();
                render_partedit(&win);
            } else if (evt.ascii == 'b' || evt.ascii == 'B') {
                do_toggle_boot();
                render_partedit(&win);
            } else if (evt.ascii == 'w' || evt.ascii == 'W') {
                do_write_mbr();
                render_partedit(&win);
            } else if (evt.ascii == 'h' || evt.ascii == 'H') {
                g_hex_view = !g_hex_view;
                if (g_hex_view && !g_has_hex) load_hex_sector(0);
                render_partedit(&win);
            } else if (evt.ascii == 'r' || evt.ascii == 'R') {
                const char *cur = (g_sel_disk >= 0) ? g_disks[g_sel_disk].name : NULL;
                refresh_disks(cur);
                render_partedit(&win);
            }
        }
    }

    gui_destroy_window(&win);
    return 0;
}
