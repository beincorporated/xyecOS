#include "libgui.h"
#include "uutil.h"

#define WIN_W 660
#define WIN_H 430

#define MAX_ENTRIES  64
#define VISIBLE_ROWS 14
#define ROW_H        23
#define FILE_BUF_MAX 8192
#define NAME_IN_MAX  24

typedef enum {
    INPUT_NONE = 0,
    INPUT_NEW_FILE,
    INPUT_NEW_DIR
} input_mode_t;

static fs_dir_entry_t g_entries[MAX_ENTRIES];
static uint32_t g_entry_count = 0;
static int g_selected = -1;
static int g_scroll = 0;

static char g_cur_path[128] = "/";
static char g_sel_full_path[160] = "";
static fs_dir_entry_t g_sel_stat;
static int32_t g_sel_fsize = -1;
static bool g_has_stat = false;

static char g_file_buf[FILE_BUF_MAX + 1];
static uint32_t g_file_len = 0;
static bool g_hex_mode = false;
static bool g_edit_mode = false;

static input_mode_t g_input_mode = INPUT_NONE;
static char g_input_buf[NAME_IN_MAX];
static int g_input_len = 0;

static fs_info_t g_fs_info;
static bool g_fs_ok = false;
static char g_status[80] = "Готово.";

static int g_last_click_idx = -1;
static uint32_t g_last_click_tick = 0;

static bool str_ends_with_xxx(const char *s) {
    size_t len = strlen(s);
    if (len < 4) return false;
    const char *ext = s + len - 4;
    if (ext[0] != '.') return false;
    for (int i = 1; i <= 3; i++) {
        char c = ext[i];
        if (c != 'x' && c != 'X') return false;
    }
    return true;
}

static void join_path(const char *dir, const char *name, char *out, size_t cap) {
    size_t pos = 0;
    u_buf_reset(out, cap, &pos);
    if (strcmp(dir, "/") == 0) {
        u_buf_char(out, cap, &pos, '/');
        u_buf_str(out, cap, &pos, name);
    } else {
        u_buf_str(out, cap, &pos, dir);
        u_buf_char(out, cap, &pos, '/');
        u_buf_str(out, cap, &pos, name);
    }
}

static void pop_path(char *path) {
    size_t len = strlen(path);
    if (len <= 1) {
        strcpy(path, "/");
        return;
    }
    while (len > 1 && path[len - 1] == '/') len--;
    while (len > 1 && path[len - 1] != '/') len--;
    if (len <= 1) {
        strcpy(path, "/");
    } else {
        path[len - 1] = '\0';
    }
}

static void set_status_err(const char *prefix, int err) {
    size_t pos = 0;
    u_buf_reset(g_status, sizeof(g_status), &pos);
    u_buf_str(g_status, sizeof(g_status), &pos, prefix);
    u_buf_str(g_status, sizeof(g_status), &pos, " (код ");
    u_buf_i32(g_status, sizeof(g_status), &pos, err);
    u_buf_str(g_status, sizeof(g_status), &pos, ")");
}

static void load_selected_preview(void) {
    g_has_stat = false;
    g_sel_fsize = -1;
    g_file_len = 0;
    g_file_buf[0] = '\0';
    g_sel_full_path[0] = '\0';

    if (g_selected < 0 || (uint32_t)g_selected >= g_entry_count) return;

    const fs_dir_entry_t *e = &g_entries[g_selected];
    if (strcmp(e->name, ".") == 0 || strcmp(e->name, "..") == 0) return;

    join_path(g_cur_path, e->name, g_sel_full_path, sizeof(g_sel_full_path));
    if (sys_fs_stat(g_sel_full_path, &g_sel_stat) == 0) {
        g_has_stat = true;
    }

    if (!e->is_dir) {
        g_sel_fsize = sys_fs_get_size(g_sel_full_path);
        uint32_t out_sz = 0;
        int r = sys_fs_read_file(g_sel_full_path, g_file_buf, FILE_BUF_MAX, &out_sz);
        if (r == 0) {
            g_file_len = out_sz;
            g_file_buf[g_file_len] = '\0';
        }
    }
}

static void refresh_dir(bool keep_selection) {
    g_fs_ok = (sys_fs_info(&g_fs_info) == 0);
    uint32_t cnt = 0;
    int r = sys_fs_read_dir(g_cur_path, g_entries, MAX_ENTRIES, &cnt);
    if (r != 0) {
        g_entry_count = 0;
        g_selected = -1;
        set_status_err("Ошибка чтения каталога", r);
        load_selected_preview();
        return;
    }

    g_entry_count = cnt;
    if (!keep_selection || g_selected < 0 || (uint32_t)g_selected >= g_entry_count) {
        g_selected = (g_entry_count > 0) ? 0 : -1;
        g_scroll = 0;
    }
    load_selected_preview();
}

static void open_entry(int idx) {
    if (idx < 0 || (uint32_t)idx >= g_entry_count) return;
    const fs_dir_entry_t *e = &g_entries[idx];

    if (e->is_dir) {
        if (strcmp(e->name, ".") == 0) {
            refresh_dir(false);
        } else if (strcmp(e->name, "..") == 0) {
            pop_path(g_cur_path);
            g_selected = 0;
            g_scroll = 0;
            refresh_dir(false);
        } else {
            char next_path[128];
            join_path(g_cur_path, e->name, next_path, sizeof(next_path));
            strcpy(g_cur_path, next_path);
            g_selected = 0;
            g_scroll = 0;
            refresh_dir(false);
        }
        size_t pos = 0;
        u_buf_reset(g_status, sizeof(g_status), &pos);
        u_buf_str(g_status, sizeof(g_status), &pos, "Открыто: ");
        u_buf_str(g_status, sizeof(g_status), &pos, g_cur_path);
    } else if (str_ends_with_xxx(e->name)) {
        char path[160];
        join_path(g_cur_path, e->name, path, sizeof(path));
        int pid = sys_spawn(path);
        size_t pos = 0;
        u_buf_reset(g_status, sizeof(g_status), &pos);
        if (pid > 0) {
            u_buf_str(g_status, sizeof(g_status), &pos, "Запущено: ");
            u_buf_str(g_status, sizeof(g_status), &pos, e->name);
            u_buf_str(g_status, sizeof(g_status), &pos, " pid=");
            u_buf_i32(g_status, sizeof(g_status), &pos, pid);
        } else {
            set_status_err("Ошибка запуска", pid);
        }
    }
}

static void save_edited_file(void) {
    if (!g_edit_mode || g_sel_full_path[0] == '\0') return;
    int r = sys_fs_write_file(g_sel_full_path, g_file_buf, g_file_len);
    if (r == 0) {
        g_edit_mode = false;
        size_t pos = 0;
        u_buf_reset(g_status, sizeof(g_status), &pos);
        u_buf_str(g_status, sizeof(g_status), &pos, "Сохранено: ");
        u_buf_u32(g_status, sizeof(g_status), &pos, g_file_len);
        u_buf_str(g_status, sizeof(g_status), &pos, " байт в ");
        u_buf_str(g_status, sizeof(g_status), &pos, g_sel_full_path);
        refresh_dir(true);
    } else {
        set_status_err("Ошибка записи", r);
    }
}

static void delete_selected(void) {
    if (g_selected < 0 || (uint32_t)g_selected >= g_entry_count) return;
    const fs_dir_entry_t *e = &g_entries[g_selected];
    if (strcmp(e->name, ".") == 0 || strcmp(e->name, "..") == 0) {
        strcpy(g_status, "Нельзя удалить . или ..");
        return;
    }
    char path[160];
    join_path(g_cur_path, e->name, path, sizeof(path));
    int r = e->is_dir ? sys_fs_rmdir(path) : sys_fs_delete_file(path);
    if (r == 0) {
        size_t pos = 0;
        u_buf_reset(g_status, sizeof(g_status), &pos);
        u_buf_str(g_status, sizeof(g_status), &pos, "Удалено: ");
        u_buf_str(g_status, sizeof(g_status), &pos, path);
        refresh_dir(false);
    } else {
        set_status_err(e->is_dir ? "Ошибка удаления папки" : "Ошибка удаления файла", r);
    }
}

static void commit_input(void) {
    if (g_input_len <= 0) {
        g_input_mode = INPUT_NONE;
        strcpy(g_status, "Отменено.");
        return;
    }
    char path[160];
    join_path(g_cur_path, g_input_buf, path, sizeof(path));

    if (g_input_mode == INPUT_NEW_DIR) {
        int r = sys_fs_mkdir(path);
        g_input_mode = INPUT_NONE;
        if (r == 0) {
            size_t pos = 0;
            u_buf_reset(g_status, sizeof(g_status), &pos);
            u_buf_str(g_status, sizeof(g_status), &pos, "Создана папка: ");
            u_buf_str(g_status, sizeof(g_status), &pos, path);
            refresh_dir(false);
        } else {
            set_status_err("Ошибка создания папки", r);
        }
    } else if (g_input_mode == INPUT_NEW_FILE) {
        const char *init_txt = "Новый файл\n";
        int r = sys_fs_write_file(path, init_txt, (uint32_t)strlen(init_txt));
        g_input_mode = INPUT_NONE;
        if (r == 0) {
            size_t pos = 0;
            u_buf_reset(g_status, sizeof(g_status), &pos);
            u_buf_str(g_status, sizeof(g_status), &pos, "Создан файл: ");
            u_buf_str(g_status, sizeof(g_status), &pos, path);
            refresh_dir(false);
        } else {
            set_status_err("Ошибка создания файла", r);
        }
    }
}

static void render_preview_text(gui_window_t *win) {
    int32_t px = 322;
    int32_t py = 118;
    int32_t max_cols = 40;
    int32_t max_rows = 22;

    if (g_hex_mode && !g_edit_mode) {
        uint32_t off = 0;
        for (int row = 0; row < 20 && off < g_file_len; row++) {
            char line[48];
            size_t pos = 0;
            u_buf_reset(line, sizeof(line), &pos);
            u_buf_hex(line, sizeof(line), &pos, off, 4);
            u_buf_str(line, sizeof(line), &pos, ": ");
            for (uint32_t i = 0; i < 8; i++) {
                if (off + i < g_file_len) {
                    u_buf_hex(line, sizeof(line), &pos, (uint8_t)g_file_buf[off + i], 2);
                    u_buf_char(line, sizeof(line), &pos, ' ');
                } else {
                    u_buf_str(line, sizeof(line), &pos, "   ");
                }
            }
            u_buf_char(line, sizeof(line), &pos, ' ');
            for (uint32_t i = 0; i < 8 && off + i < g_file_len; i++) {
                char c = g_file_buf[off + i];
                u_buf_char(line, sizeof(line), &pos, (c >= 0x20 && c <= 0x7E) ? c : '.');
            }
            gui_draw_text(win, px, py + row * 13, line, 0xFFCFD8DC, 1);
            off += 8;
        }
        return;
    }

    int32_t col = 0;
    int32_t row = 0;
    for (uint32_t i = 0; i < g_file_len && row < max_rows; i++) {
        char c = g_file_buf[i];
        if (c == '\r') continue;
        if (c == '\n') {
            col = 0;
            row++;
            continue;
        }
        char disp = (c >= 0x20 && c <= 0x7E) ? c : '.';
        gui_draw_char(win, px + col * 8, py + row * 12, disp, 0xFFECEFF1, 1);
        col++;
        if (col >= max_cols) {
            col = 0;
            row++;
        }
    }

    if (g_edit_mode && row < max_rows) {
        gui_fill_rect(win, px + col * 8, py + row * 12, 7, 9, 0xFF64B5F6);
    }
}

static void render_fm(gui_window_t *win) {
    gui_clear(win, 0xFF1A222D);

    /* Toolbar */
    gui_fill_rect(win, 0, 0, WIN_W, 34, 0xFF243040);
    gui_fill_rect(win, 0, 33, WIN_W, 1, 0xFF394B5E);

    gui_draw_button(win,   6, 6, 42, 22, "Вверх", 0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win,  54, 6, 46, 22, "Обнов", 0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win, 106, 6, 54, 22, "+Файл", 0xFF254B36, 0xFF66BB6A, 0xFFE8F5E9);
    gui_draw_button(win, 166, 6, 54, 22, "+Папка", 0xFF254B36, 0xFF66BB6A, 0xFFE8F5E9);

    if (g_edit_mode) {
        gui_draw_button(win, 226, 6, 50, 22, "Сохр.", 0xFF2D5F9A, 0xFF64B5F6, 0xFFFFFFFF);
        gui_draw_button(win, 282, 6, 54, 22, "Отмена", 0xFF4A2528, 0xFFEF5350, 0xFFFFCDD2);
    } else {
        gui_draw_button(win, 226, 6, 50, 22, "Правка", 0xFF2D5F9A, 0xFF64B5F6, 0xFFFFFFFF);
        gui_draw_button(win, 282, 6, 46, 22, "Удал.", 0xFF4A2528, 0xFFEF5350, 0xFFFFCDD2);
    }

    bool can_run = (g_selected >= 0 && (uint32_t)g_selected < g_entry_count &&
                    !g_entries[g_selected].is_dir && str_ends_with_xxx(g_entries[g_selected].name));
    gui_draw_button(win, 334, 6, 52, 22, "Запуск",
                    can_run ? 0xFF1B5E20 : 0xFF222B35,
                    can_run ? 0xFF81C784 : 0xFF3E4C5E,
                    can_run ? 0xFFFFFFFF : 0xFF607D8B);

    gui_draw_button(win, 392, 6, 44, 22, g_hex_mode ? "Текст" : "Шест.", 0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);

    if (g_fs_ok) {
        char fs_hdr[32];
        size_t p = 0;
        u_buf_reset(fs_hdr, sizeof(fs_hdr), &p);
        u_buf_str(fs_hdr, sizeof(fs_hdr), &p, g_fs_info.dev_name);
        u_buf_str(fs_hdr, sizeof(fs_hdr), &p, " FAT");
        u_buf_u32(fs_hdr, sizeof(fs_hdr), &p, g_fs_info.fat_type);
        gui_draw_text(win, 446, 13, fs_hdr, 0xFF90CAF9, 1);
    }

    /* Path / Input bar */
    gui_fill_rect(win, 6, 39, WIN_W - 12, 20, 0xFF141B24);
    gui_draw_rect(win, 6, 39, WIN_W - 12, 20, 0xFF314357);

    char pbar[80];
    size_t p = 0;
    u_buf_reset(pbar, sizeof(pbar), &p);
    if (g_input_mode != INPUT_NONE) {
        u_buf_str(pbar, sizeof(pbar), &p,
                  g_input_mode == INPUT_NEW_DIR ? "Имя папки: " : "Имя файла: ");
        u_buf_str(pbar, sizeof(pbar), &p, g_input_buf);
        u_buf_str(pbar, sizeof(pbar), &p, "_  [Enter - OK, Esc - отмена]");
        gui_draw_text(win, 12, 45, pbar, 0xFFFFEE58, 1);
    } else if (g_edit_mode) {
        u_buf_str(pbar, sizeof(pbar), &p, "ПРАВКА: ");
        u_buf_str(pbar, sizeof(pbar), &p, g_sel_full_path);
        u_buf_str(pbar, sizeof(pbar), &p, "  (Ctrl+S - сохранить)");
        gui_draw_text(win, 12, 45, pbar, 0xFF81C784, 1);
    } else {
        u_buf_str(pbar, sizeof(pbar), &p, "Путь: ");
        u_buf_str(pbar, sizeof(pbar), &p, g_cur_path);
        u_buf_str(pbar, sizeof(pbar), &p, "  (");
        u_buf_u32(pbar, sizeof(pbar), &p, g_entry_count);
        u_buf_str(pbar, sizeof(pbar), &p, " элементов)");
        gui_draw_text(win, 12, 45, pbar, 0xFFECEFF1, 1);
    }

    /* Left Pane: Directory Listing */
    gui_fill_rect(win, 6, 64, 300, 338, 0xFF161E28);
    gui_draw_rect(win, 6, 64, 300, 338, 0xFF2F4154);

    for (int row = 0; row < VISIBLE_ROWS; row++) {
        int idx = g_scroll + row;
        if (idx >= (int)g_entry_count) break;
        const fs_dir_entry_t *e = &g_entries[idx];
        int32_t ry = 68 + row * ROW_H;

        if (idx == g_selected) {
            gui_fill_rect(win, 8, ry, 296, ROW_H - 1, 0xFF284B73);
        }

        gui_draw_text(win, 14, ry + 7, e->is_dir ? "[D]" : "[F]",
                      e->is_dir ? 0xFFFFCA28 : 0xFF64B5F6, 1);
        gui_draw_text(win, 44, ry + 7, e->name, 0xFFECEFF1, 1);

        char sz[16];
        size_t sp = 0;
        u_buf_reset(sz, sizeof(sz), &sp);
        if (e->is_dir) {
            u_buf_str(sz, sizeof(sz), &sp, "<ПАПКА>");
        } else {
            u_buf_bytes_human(sz, sizeof(sz), &sp, e->size);
        }
        int32_t slen = (int32_t)strlen(sz);
        gui_draw_text(win, 298 - slen * 8, ry + 7, sz, 0xFFB0BEC5, 1);
    }

    if (g_entry_count == 0) {
        gui_draw_text(win, 20, 80, "(пусто)", 0xFF78909C, 1);
    }

    /* Right Pane: Stat + Preview / Editor */
    gui_fill_rect(win, 314, 64, 340, 338, 0xFF161E28);
    gui_draw_rect(win, 314, 64, 340, 338, 0xFF2F4154);
    gui_fill_rect(win, 314, 110, 340, 1, 0xFF2F4154);

    if (g_has_stat) {
        char info[64];
        size_t ip = 0;
        u_buf_reset(info, sizeof(info), &ip);
        u_buf_str(info, sizeof(info), &ip, g_sel_stat.name);
        u_buf_str(info, sizeof(info), &ip, g_sel_stat.is_dir ? "  [папка]" : "  [файл]");
        gui_draw_text(win, 322, 70, info, 0xFFFFFFFF, 1);

        ip = 0;
        u_buf_reset(info, sizeof(info), &ip);
        u_buf_str(info, sizeof(info), &ip, "Размер: ");
        if (g_sel_stat.is_dir) {
            u_buf_str(info, sizeof(info), &ip, "-");
        } else {
            u_buf_i32(info, sizeof(info), &ip, g_sel_fsize >= 0 ? g_sel_fsize : (int32_t)g_sel_stat.size);
            u_buf_str(info, sizeof(info), &ip, " Б");
        }
        u_buf_str(info, sizeof(info), &ip, "  Класт: ");
        u_buf_u32(info, sizeof(info), &ip, g_sel_stat.first_cluster);
        gui_draw_text(win, 322, 84, info, 0xFFB0BEC5, 1);

        ip = 0;
        u_buf_reset(info, sizeof(info), &ip);
        u_buf_str(info, sizeof(info), &ip, "Атр: ");
        if (g_sel_stat.attr & FS_ATTR_READ_ONLY) u_buf_str(info, sizeof(info), &ip, "ТЧ ");
        if (g_sel_stat.attr & FS_ATTR_HIDDEN)    u_buf_str(info, sizeof(info), &ip, "СКР ");
        if (g_sel_stat.attr & FS_ATTR_SYSTEM)    u_buf_str(info, sizeof(info), &ip, "СИСТ ");
        if (g_sel_stat.attr & FS_ATTR_ARCHIVE)   u_buf_str(info, sizeof(info), &ip, "АРХ ");
        if (g_sel_stat.attr & FS_ATTR_DIRECTORY) u_buf_str(info, sizeof(info), &ip, "ПАП ");
        gui_draw_text(win, 322, 97, info, 0xFF81C784, 1);

        if (!g_sel_stat.is_dir) {
            render_preview_text(win);
        } else {
            gui_draw_text(win, 322, 124, "Двойной щелчок или Enter", 0xFF78909C, 1);
            gui_draw_text(win, 322, 138, "откроет папку.", 0xFF78909C, 1);
        }
    } else {
        gui_draw_text(win, 322, 80, "Выберите файл или папку.", 0xFF78909C, 1);
    }

    /* Status bar */
    gui_fill_rect(win, 0, 406, WIN_W, 24, 0xFF121820);
    gui_fill_rect(win, 0, 406, WIN_W, 1, 0xFF2C3E50);
    gui_draw_text(win, 8, 414, g_status, 0xFFCFD8DC, 1);

    if (g_fs_ok) {
        char fstat[48];
        size_t fp = 0;
        u_buf_reset(fstat, sizeof(fstat), &fp);
        u_buf_str(fstat, sizeof(fstat), &fp, "Свободно ");
        u_buf_u32(fstat, sizeof(fstat), &fp, g_fs_info.free_clusters);
        u_buf_str(fstat, sizeof(fstat), &fp, "/");
        u_buf_u32(fstat, sizeof(fstat), &fp, g_fs_info.total_clusters);
        u_buf_str(fstat, sizeof(fstat), &fp, " класт.");
        int32_t flen = (int32_t)strlen(fstat);
        gui_draw_text(win, WIN_W - 8 - flen * 8, 414, fstat, 0xFF90A4AE, 1);
    }

    gui_present(win);
}

static void move_selection(int delta) {
    if (g_entry_count == 0) return;
    int next = g_selected + delta;
    if (next < 0) next = 0;
    if (next >= (int)g_entry_count) next = (int)g_entry_count - 1;
    if (next != g_selected) {
        g_selected = next;
        if (g_selected < g_scroll) g_scroll = g_selected;
        if (g_selected >= g_scroll + VISIBLE_ROWS) g_scroll = g_selected - VISIBLE_ROWS + 1;
        load_selected_preview();
    }
}

int main(void) {
    gui_window_t win;
    if (!gui_create_window(&win, 90, 56, WIN_W, WIN_H, "Файловый менеджер")) {
        sys_debug_log("файловый менеджер: не удалось создать окно");
        return 1;
    }

    sys_debug_log("файловый менеджер: запущен");
    refresh_dir(false);
    render_fm(&win);

    win_event_t evt;
    while (sys_win_wait_event((uint32_t)win.id, &evt) > 0) {
        if (evt.type == WIN_EVT_CLOSE) {
            break;
        } else if (evt.type == WIN_EVT_MOUSE_DOWN && (evt.buttons & 1)) {
            if (g_edit_mode) {
                if (gui_hit_rect(evt.x, evt.y, 226, 6, 50, 22)) {
                    save_edited_file();
                    render_fm(&win);
                } else if (gui_hit_rect(evt.x, evt.y, 282, 6, 54, 22)) {
                    g_edit_mode = false;
                    load_selected_preview();
                    strcpy(g_status, "Правка отменена.");
                    render_fm(&win);
                }
                continue;
            }

            if (gui_hit_rect(evt.x, evt.y, 6, 6, 42, 22)) {
                pop_path(g_cur_path);
                refresh_dir(false);
                render_fm(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 54, 6, 46, 22)) {
                refresh_dir(true);
                strcpy(g_status, "Обновлено.");
                render_fm(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 106, 6, 54, 22)) {
                g_input_mode = INPUT_NEW_FILE;
                g_input_len = 0;
                g_input_buf[0] = '\0';
                render_fm(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 166, 6, 54, 22)) {
                g_input_mode = INPUT_NEW_DIR;
                g_input_len = 0;
                g_input_buf[0] = '\0';
                render_fm(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 226, 6, 50, 22)) {
                if (g_has_stat && !g_sel_stat.is_dir) {
                    g_edit_mode = true;
                    g_hex_mode = false;
                    strcpy(g_status, "Правка файла...");
                    render_fm(&win);
                } else {
                    strcpy(g_status, "Выберите файл для правки.");
                    render_fm(&win);
                }
            } else if (gui_hit_rect(evt.x, evt.y, 282, 6, 46, 22)) {
                delete_selected();
                render_fm(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 334, 6, 52, 22)) {
                if (g_selected >= 0) open_entry(g_selected);
                render_fm(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 392, 6, 44, 22)) {
                g_hex_mode = !g_hex_mode;
                render_fm(&win);
            } else if (gui_hit_rect(evt.x, evt.y, 8, 68, 296, VISIBLE_ROWS * ROW_H)) {
                int row = (evt.y - 68) / ROW_H;
                int idx = g_scroll + row;
                if (idx >= 0 && (uint32_t)idx < g_entry_count) {
                    uint32_t now = sys_get_ticks();
                    if (idx == g_last_click_idx && (now - g_last_click_tick) < 450) {
                        open_entry(idx);
                        g_last_click_idx = -1;
                    } else {
                        g_selected = idx;
                        g_last_click_idx = idx;
                        g_last_click_tick = now;
                        load_selected_preview();
                    }
                    render_fm(&win);
                }
            }
        } else if (evt.type == WIN_EVT_KEY_DOWN) {
            if (g_input_mode != INPUT_NONE) {
                if (evt.keycode == KEY_ESC) {
                    g_input_mode = INPUT_NONE;
                    strcpy(g_status, "Отменено.");
                    render_fm(&win);
                } else if (evt.ascii == '\n') {
                    commit_input();
                    render_fm(&win);
                } else if (evt.ascii == '\b') {
                    if (g_input_len > 0) {
                        g_input_buf[--g_input_len] = '\0';
                        render_fm(&win);
                    }
                } else if (evt.ascii >= 0x21 && evt.ascii <= 0x7E && evt.ascii != '/') {
                    if (g_input_len + 1 < NAME_IN_MAX) {
                        g_input_buf[g_input_len++] = evt.ascii;
                        g_input_buf[g_input_len] = '\0';
                        render_fm(&win);
                    }
                }
            } else if (g_edit_mode) {
                if (evt.keycode == KEY_ESC) {
                    g_edit_mode = false;
                    load_selected_preview();
                    strcpy(g_status, "Правка отменена.");
                    render_fm(&win);
                } else if ((evt.modifiers & KBD_MOD_CTRL) && (evt.ascii == 's' || evt.ascii == 'S')) {
                    save_edited_file();
                    render_fm(&win);
                } else if (evt.ascii == '\b') {
                    if (g_file_len > 0) {
                        g_file_buf[--g_file_len] = '\0';
                        render_fm(&win);
                    }
                } else if (evt.ascii == '\n' || (evt.ascii >= 0x20 && evt.ascii <= 0x7E)) {
                    if (g_file_len < FILE_BUF_MAX) {
                        g_file_buf[g_file_len++] = evt.ascii;
                        g_file_buf[g_file_len] = '\0';
                        render_fm(&win);
                    }
                }
            } else {
                if (evt.keycode == KEY_ESC || evt.ascii == 27) {
                    break;
                } else if (evt.keycode == KEY_UP) {
                    move_selection(-1);
                    render_fm(&win);
                } else if (evt.keycode == KEY_DOWN) {
                    move_selection(1);
                    render_fm(&win);
                } else if (evt.keycode == KEY_PGUP) {
                    move_selection(-VISIBLE_ROWS);
                    render_fm(&win);
                } else if (evt.keycode == KEY_PGDN) {
                    move_selection(VISIBLE_ROWS);
                    render_fm(&win);
                } else if (evt.ascii == '\n') {
                    if (g_selected >= 0) open_entry(g_selected);
                    render_fm(&win);
                } else if (evt.ascii == '\b') {
                    pop_path(g_cur_path);
                    refresh_dir(false);
                    render_fm(&win);
                } else if (evt.keycode == KEY_DELETE) {
                    delete_selected();
                    render_fm(&win);
                } else if (evt.ascii == 'n' || evt.ascii == 'N') {
                    g_input_mode = INPUT_NEW_FILE;
                    g_input_len = 0;
                    g_input_buf[0] = '\0';
                    render_fm(&win);
                } else if (evt.ascii == 'm' || evt.ascii == 'M') {
                    g_input_mode = INPUT_NEW_DIR;
                    g_input_len = 0;
                    g_input_buf[0] = '\0';
                    render_fm(&win);
                } else if (evt.ascii == 'h' || evt.ascii == 'H') {
                    g_hex_mode = !g_hex_mode;
                    render_fm(&win);
                } else if (evt.ascii == 'r' || evt.ascii == 'R') {
                    refresh_dir(true);
                    strcpy(g_status, "Обновлено.");
                    render_fm(&win);
                }
            }
        }
    }

    gui_destroy_window(&win);
    return 0;
}
