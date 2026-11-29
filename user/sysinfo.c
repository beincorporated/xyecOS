#include "libgui.h"
#include "uutil.h"

#define WIN_W 460
#define WIN_H 380
#define MAX_DISKS 12

static fs_info_t g_fs;
static bool g_fs_ok = false;
static disk_info_t g_disks[MAX_DISKS];
static int g_disk_count = 0;
static uint32_t g_ticks = 0;
static char g_status[48] = "";

static void refresh(void) {
    g_fs_ok = (sys_fs_info(&g_fs) == 0);
    g_disk_count = sys_disk_count();
    if (g_disk_count > MAX_DISKS) g_disk_count = MAX_DISKS;
    for (int i = 0; i < g_disk_count; i++) {
        sys_disk_get_info((uint32_t)i, &g_disks[i]);
    }
    g_ticks = sys_get_ticks();
    size_t pos = 0;
    u_buf_reset(g_status, sizeof(g_status), &pos);
    u_buf_str(g_status, sizeof(g_status), &pos, "Обновлено: тактов ");
    u_buf_u32(g_status, sizeof(g_status), &pos, g_ticks);
}

static void render(gui_window_t *win) {
    gui_clear(win, 0xFF161E28);

    gui_fill_rect(win, 0, 0, WIN_W, 54, 0xFF223042);
    gui_fill_rect(win, 0, 53, WIN_W, 1, 0xFF3A506B);
    gui_draw_text(win, 14, 10, "Сведения о системе", 0xFFECEFF1, 2);
    gui_draw_text(win, 14, 36, "xyecOS 0.0 - 32-битная ОС", 0xFF90A4AE, 1);

    gui_fill_rect(win, 12, 64, WIN_W - 24, 116, 0xFF202B38);
    gui_draw_rect(win, 12, 64, WIN_W - 24, 116, 0xFF34465A);
    gui_draw_text(win, 22, 72, "Файловая система", 0xFF90CAF9, 1);

    char line[96];
    size_t pos = 0;
    if (g_fs_ok) {
        uint64_t total = (uint64_t)g_fs.total_clusters * g_fs.cluster_size;
        uint64_t freeb = (uint64_t)g_fs.free_clusters * g_fs.cluster_size;
        uint32_t used_pct = g_fs.total_clusters
                          ? ((g_fs.total_clusters - g_fs.free_clusters) * 100u / g_fs.total_clusters)
                          : 0;

        u_buf_reset(line, sizeof(line), &pos);
        u_buf_str(line, sizeof(line), &pos, "Устройство: ");
        u_buf_str(line, sizeof(line), &pos, g_fs.dev_name);
        u_buf_str(line, sizeof(line), &pos, "   FAT");
        u_buf_u32(line, sizeof(line), &pos, g_fs.fat_type);
        gui_draw_text(win, 22, 92, line, 0xFFFFFFFF, 1);

        pos = 0; u_buf_reset(line, sizeof(line), &pos);
        u_buf_str(line, sizeof(line), &pos, "Сектор: ");
        u_buf_u32(line, sizeof(line), &pos, g_fs.bytes_per_sector);
        u_buf_str(line, sizeof(line), &pos, " Б   Кластер: ");
        u_buf_u32(line, sizeof(line), &pos, g_fs.cluster_size);
        u_buf_str(line, sizeof(line), &pos, " Б");
        gui_draw_text(win, 22, 108, line, 0xFFCFD8DC, 1);

        pos = 0; u_buf_reset(line, sizeof(line), &pos);
        u_buf_str(line, sizeof(line), &pos, "Кластеров: ");
        u_buf_u32(line, sizeof(line), &pos, g_fs.total_clusters);
        u_buf_str(line, sizeof(line), &pos, "   Свободно: ");
        u_buf_u32(line, sizeof(line), &pos, g_fs.free_clusters);
        gui_draw_text(win, 22, 124, line, 0xFFCFD8DC, 1);

        pos = 0; u_buf_reset(line, sizeof(line), &pos);
        u_buf_str(line, sizeof(line), &pos, "Занято: ");
        u_buf_u32(line, sizeof(line), &pos, used_pct);
        u_buf_str(line, sizeof(line), &pos, "%   Всего: ");
        u_buf_bytes_human(line, sizeof(line), &pos, total);
        u_buf_str(line, sizeof(line), &pos, "   Свободно: ");
        u_buf_bytes_human(line, sizeof(line), &pos, freeb);
        gui_draw_text(win, 22, 140, line, 0xFF81C784, 1);

        pos = 0; u_buf_reset(line, sizeof(line), &pos);
        u_buf_str(line, sizeof(line), &pos, "Тактов: ");
        u_buf_u32(line, sizeof(line), &pos, g_ticks);
        u_buf_str(line, sizeof(line), &pos, "   (~");
        u_buf_u32(line, sizeof(line), &pos, g_ticks / 1000);
        u_buf_str(line, sizeof(line), &pos, " с)");
        gui_draw_text(win, 22, 156, line, 0xFF90A4AE, 1);
    } else {
        gui_draw_text(win, 22, 96, "Корневой раздел не смонтирован", 0xFFEF5350, 1);
    }

    gui_fill_rect(win, 12, 188, WIN_W - 24, 142, 0xFF202B38);
    gui_draw_rect(win, 12, 188, WIN_W - 24, 142, 0xFF34465A);
    gui_draw_text(win, 22, 196, "Блочные устройства", 0xFF90CAF9, 1);

    if (g_disk_count == 0) {
        gui_draw_text(win, 22, 218, "Устройства не найдены", 0xFF78909C, 1);
    } else {
        for (int i = 0; i < g_disk_count && i < 9; i++) {
            disk_info_t *d = &g_disks[i];
            char row[80];
            size_t p = 0;
            u_buf_reset(row, sizeof(row), &p);
            u_buf_str(row, sizeof(row), &p, d->name);
            while (p < 20) u_buf_char(row, sizeof(row), &p, ' ');
            u_buf_str(row, sizeof(row), &p, d->is_partition ? "раздел " : "диск   ");
            u_buf_bytes_human(row, sizeof(row), &p,
                              d->total_sectors * (uint64_t)d->sector_size);
            u_buf_str(row, sizeof(row), &p, d->read_only ? "  ТЧ" : "  РЗ");
            gui_draw_text(win, 22, 216 + i * 12, row, 0xFFECEFF1, 1);
        }
    }

    gui_fill_rect(win, 0, WIN_H - 40, WIN_W, 40, 0xFF0E141C);
    gui_fill_rect(win, 0, WIN_H - 40, WIN_W, 1, 0xFF2C3E50);
    gui_draw_text(win, 12, WIN_H - 27, g_status, 0xFFCFD8DC, 1);
    gui_draw_button(win, 300, WIN_H - 35, 76, 26, "Обновить", 0xFF263445, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win, 384, WIN_H - 35, 64, 26, "Выход", 0xFF4A2528, 0xFFEF5350, 0xFFFFCDD2);

    gui_present(win);
}

int main(void) {
    gui_window_t win;
    if (!gui_create_window(&win, 280, 160, WIN_W, WIN_H, "Сведения о системе")) {
        return 1;
    }

    refresh();
    render(&win);

    win_event_t evt;
    while (sys_win_wait_event((uint32_t)win.id, &evt) > 0) {
        if (evt.type == WIN_EVT_CLOSE) {
            break;
        } else if (evt.type == WIN_EVT_MOUSE_DOWN && (evt.buttons & 1)) {
            if (gui_hit_rect(evt.x, evt.y, 300, WIN_H - 35, 76, 26)) {
                refresh();
                render(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 384, WIN_H - 35, 64, 26)) {
                break;
            }
        } else if (evt.type == WIN_EVT_KEY_DOWN) {
            if (evt.keycode == KEY_ESC || evt.ascii == 27) break;
            if (evt.ascii == 'r' || evt.ascii == 'R') refresh();
            render(&win);
        }
    }

    gui_destroy_window(&win);
    return 0;
}
