#include "libgui.h"
#include "uutil.h"

#define WIN_W 520
#define WIN_H 400

typedef struct {
    const char *key_label;
    const char *title;
    const char *desc;
    const char *path;
    uint32_t    accent;
    int32_t     x, y, w, h;
} app_card_t;

static const app_card_t app_cards[6] = {
    { "[1]", "Файловый менеджер",  "Файлы и папки",        "/apps/filemanager.xxx", 0xFF42A5F5,  14, 144, 240, 58 },
    { "[2]", "Редактор разделов",   "MBR/GPT и диски",      "/apps/partedit.xxx",    0xFF66BB6A, 266, 144, 240, 58 },
    { "[3]", "Текстовый редактор", "Создание и правка",    "/apps/note.xxx",        0xFFFFCA28,  14, 208, 240, 58 },
    { "[4]", "Калькулятор",        "Арифметика",           "/apps/calc.xxx",        0xFFEF5350, 266, 208, 240, 58 },
    { "[5]", "Терминал",           "Команды и файлы",      "/apps/terminal.xxx",    0xFF26C6DA,  14, 272, 240, 58 },
    { "[6]", "Сведения о системе", "Диски и память",       "/apps/sysinfo.xxx",     0xFFAB47BC, 266, 272, 240, 58 }
};

static fs_info_t g_fs_info;
static bool g_fs_ok = false;
static int g_total_devs = 0;
static int g_whole_disks = 0;
static int g_parts = 0;
static char g_status[72] = "Готово.";

static void refresh_sys_info(void) {
    g_fs_ok = (sys_fs_info(&g_fs_info) == 0);
    g_total_devs = sys_disk_count();
    g_whole_disks = 0;
    g_parts = 0;

    for (int i = 0; i < g_total_devs; i++) {
        disk_info_t di;
        if (sys_disk_get_info((uint32_t)i, &di) == 0) {
            if (di.is_partition) g_parts++;
            else g_whole_disks++;
        }
    }
}

static void launch_app(int idx) {
    if (idx < 0 || idx >= 6) return;
    const app_card_t *c = &app_cards[idx];
    int pid = sys_spawn(c->path);
    size_t pos = 0;
    u_buf_reset(g_status, sizeof(g_status), &pos);
    if (pid > 0) {
        u_buf_str(g_status, sizeof(g_status), &pos, "Запущено: ");
        u_buf_str(g_status, sizeof(g_status), &pos, c->title);
        u_buf_str(g_status, sizeof(g_status), &pos, " (pid ");
        u_buf_i32(g_status, sizeof(g_status), &pos, pid);
        u_buf_str(g_status, sizeof(g_status), &pos, ")");
    } else {
        u_buf_str(g_status, sizeof(g_status), &pos, "Ошибка запуска: ");
        u_buf_str(g_status, sizeof(g_status), &pos, c->title);
        u_buf_str(g_status, sizeof(g_status), &pos, " (");
        u_buf_i32(g_status, sizeof(g_status), &pos, pid);
        u_buf_str(g_status, sizeof(g_status), &pos, ")");
    }
}

static void render_welcome(gui_window_t *win, int hover_card) {
    gui_clear(win, 0xFF1A222D);

    gui_fill_rect(win, 0, 0, WIN_W, 64, 0xFF223042);
    gui_fill_rect(win, 0, 63, WIN_W, 1, 0xFF3A506B);
    gui_draw_text(win, 16, 12, "xyecOS", 0xFF64B5F6, 2);
    gui_draw_text(win, 108, 20, "0.0", 0xFFB0BEC5, 1);
    gui_draw_text(win, 16, 44, "Меню приложений", 0xFFECEFF1, 1);

    gui_fill_rect(win, 14, 74, WIN_W - 28, 60, 0xFF202B38);
    gui_draw_rect(win, 14, 74, WIN_W - 28, 60, 0xFF34465A);

    char line[80];
    size_t pos = 0;
    if (g_fs_ok) {
        uint64_t total_kb = ((uint64_t)g_fs_info.total_clusters * g_fs_info.cluster_size) / 1024ULL;
        uint64_t free_kb  = ((uint64_t)g_fs_info.free_clusters * g_fs_info.cluster_size) / 1024ULL;
        u_buf_str(line, sizeof(line), &pos, "Корневой FS: ");
        u_buf_str(line, sizeof(line), &pos, g_fs_info.dev_name);
        u_buf_str(line, sizeof(line), &pos, " (FAT");
        u_buf_u32(line, sizeof(line), &pos, g_fs_info.fat_type);
        u_buf_str(line, sizeof(line), &pos, "), свободно ");
        u_buf_u32(line, sizeof(line), &pos, (uint32_t)free_kb);
        u_buf_str(line, sizeof(line), &pos, "/");
        u_buf_u32(line, sizeof(line), &pos, (uint32_t)total_kb);
        u_buf_str(line, sizeof(line), &pos, " КБ");
    } else {
        u_buf_str(line, sizeof(line), &pos, "Корневой FS: не смонтирован");
    }
    gui_draw_text(win, 24, 83, line, 0xFF81C784, 1);

    pos = 0;
    u_buf_reset(line, sizeof(line), &pos);
    u_buf_str(line, sizeof(line), &pos, "Накопители: ");
    u_buf_i32(line, sizeof(line), &pos, g_total_devs);
    u_buf_str(line, sizeof(line), &pos, " (дисков ");
    u_buf_i32(line, sizeof(line), &pos, g_whole_disks);
    u_buf_str(line, sizeof(line), &pos, ", разделов ");
    u_buf_i32(line, sizeof(line), &pos, g_parts);
    u_buf_str(line, sizeof(line), &pos, ")");
    gui_draw_text(win, 24, 99, line, 0xFFECEFF1, 1);

    gui_draw_text(win, 24, 117, "Клавиши: 1-6 - запуск, Alt+Tab - окна", 0xFF90A4AE, 1);

    for (int i = 0; i < 6; i++) {
        const app_card_t *c = &app_cards[i];
        bool hovered = (i == hover_card);
        uint32_t bg = hovered ? 0xFF2B3C52 : 0xFF233040;
        uint32_t border = hovered ? c->accent : 0xFF3B4E63;

        gui_fill_rect(win, c->x, c->y, c->w, c->h, bg);
        gui_draw_rect(win, c->x, c->y, c->w, c->h, border);
        gui_fill_rect(win, c->x, c->y, 5, c->h, c->accent);

        gui_draw_text(win, c->x + 12, c->y + 10, c->key_label, c->accent, 1);
        gui_draw_text(win, c->x + 42, c->y + 10, c->title, 0xFFFFFFFF, 1);
        gui_draw_text(win, c->x + 12, c->y + 28, c->desc, 0xFFB0BEC5, 1);
    }

    gui_fill_rect(win, 0, 360, WIN_W, 40, 0xFF141B24);
    gui_fill_rect(win, 0, 360, WIN_W, 1, 0xFF2E3D4F);
    gui_draw_text(win, 14, 376, g_status, 0xFFCFD8DC, 1);

    gui_draw_button(win, 346, 366, 76, 26, "Обновить", 0xFF263445, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win, 430, 366, 76, 26, "Выход",   0xFF4A2528, 0xFFEF5350, 0xFFFFCDD2);

    gui_present(win);
}

int main(void) {
    gui_window_t win;
    if (!gui_create_window(&win, 50, 40, WIN_W, WIN_H, "xyecOS - меню")) {
        return 1;
    }

    refresh_sys_info();

    int hover_card = -1;
    render_welcome(&win, hover_card);

    win_event_t evt;
    while (sys_win_wait_event((uint32_t)win.id, &evt) > 0) {
        if (evt.type == WIN_EVT_CLOSE) {
            break;
        } else if (evt.type == WIN_EVT_MOUSE_MOVE) {
            int nh = -1;
            for (int i = 0; i < 6; i++) {
                if (gui_hit_rect(evt.x, evt.y, app_cards[i].x, app_cards[i].y, app_cards[i].w, app_cards[i].h)) {
                    nh = i;
                    break;
                }
            }
            if (nh != hover_card) {
                hover_card = nh;
                render_welcome(&win, hover_card);
            }
        } else if (evt.type == WIN_EVT_MOUSE_DOWN && (evt.buttons & 1)) {
            if (gui_hit_rect(evt.x, evt.y, 346, 366, 76, 26)) {
                refresh_sys_info();
                strcpy(g_status, "Сведения обновлены.");
                render_welcome(&win, hover_card);
            } else if (gui_hit_rect(evt.x, evt.y, 430, 366, 76, 26)) {
                break;
            } else {
                for (int i = 0; i < 6; i++) {
                    if (gui_hit_rect(evt.x, evt.y, app_cards[i].x, app_cards[i].y, app_cards[i].w, app_cards[i].h)) {
                        launch_app(i);
                        render_welcome(&win, hover_card);
                        break;
                    }
                }
            }
        } else if (evt.type == WIN_EVT_KEY_DOWN) {
            if (evt.keycode == KEY_ESC) {
                break;
            } else if (evt.ascii >= '1' && evt.ascii <= '6') {
                launch_app(evt.ascii - '1');
                render_welcome(&win, hover_card);
            } else if (evt.ascii == 'r' || evt.ascii == 'R') {
                refresh_sys_info();
                strcpy(g_status, "Сведения обновлены.");
                render_welcome(&win, hover_card);
            }
        }
    }

    gui_destroy_window(&win);
    return 0;
}
