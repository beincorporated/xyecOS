#include "libgui.h"
#include "uutil.h"

#define WIN_W 460
#define WIN_H 320
#define MAX_TEXT 4096
#define MAX_COLS 52
#define VISIBLE_ROWS 19
#define ROW_H 12
#define TOOLBAR_H 34
#define PATH_MAX 96

static char g_text[MAX_TEXT + 1];
static int g_len = 0;
static int g_cursor = 0;
static int g_view_row = 0;
static char g_path[PATH_MAX] = "/apps/note.txt";
static char g_status[80] = "";
static bool g_path_edit = false;
static int g_path_len = 0;

static int line_col(int pos) {
    int col = 0;
    for (int i = 0; i < pos && i < g_len; i++) {
        if (g_text[i] == '\n') col = 0;
        else if (++col >= MAX_COLS) col = 0;
    }
    return col;
}

static int row_of(int pos) {
    int row = 0, col = 0;
    for (int i = 0; i < pos && i < g_len; i++) {
        if (g_text[i] == '\n') { row++; col = 0; }
        else if (++col >= MAX_COLS) { row++; col = 0; }
    }
    return row;
}

static void adjust_view(void) {
    int row = row_of(g_cursor);
    if (row < g_view_row) g_view_row = row;
    if (row >= g_view_row + VISIBLE_ROWS) g_view_row = row - VISIBLE_ROWS + 1;
}

static void set_status(const char *msg) {
    size_t pos = 0;
    u_buf_reset(g_status, sizeof(g_status), &pos);
    u_buf_str(g_status, sizeof(g_status), &pos, msg);
}

static void open_file(bool quiet) {
    uint32_t sz = 0;
    int r = sys_fs_read_file(g_path, g_text, MAX_TEXT, &sz);
    if (r != 0 || sz > MAX_TEXT) {
        if (!quiet) set_status("Не удалось прочитать файл");
        g_len = 0;
        g_cursor = 0;
        g_view_row = 0;
        g_text[0] = '\0';
        return;
    }
    g_len = (int)sz;
    g_text[g_len] = '\0';
    g_cursor = 0;
    g_view_row = 0;
    size_t pos = 0;
    u_buf_reset(g_status, sizeof(g_status), &pos);
    u_buf_str(g_status, sizeof(g_status), &pos, "Открыто: ");
    u_buf_str(g_status, sizeof(g_status), &pos, g_path);
    u_buf_str(g_status, sizeof(g_status), &pos, " (");
    u_buf_u32(g_status, sizeof(g_status), &pos, sz);
    u_buf_str(g_status, sizeof(g_status), &pos, " байт)");
}

static void save_file(void) {
    int r = sys_fs_write_file(g_path, g_text, (uint32_t)g_len);
    size_t pos = 0;
    u_buf_reset(g_status, sizeof(g_status), &pos);
    if (r == 0) {
        u_buf_str(g_status, sizeof(g_status), &pos, "Сохранено: ");
    } else {
        u_buf_str(g_status, sizeof(g_status), &pos, "Ошибка записи: ");
    }
    u_buf_str(g_status, sizeof(g_status), &pos, g_path);
}

static void insert_char(char c) {
    if (g_len >= MAX_TEXT) return;
    for (int i = g_len; i > g_cursor; i--) g_text[i] = g_text[i - 1];
    g_text[g_cursor++] = c;
    g_text[++g_len] = '\0';
    adjust_view();
}

static void delete_back(void) {
    if (g_cursor <= 0) return;
    for (int i = g_cursor - 1; i < g_len - 1; i++) g_text[i] = g_text[i + 1];
    g_cursor--;
    g_len--;
    g_text[g_len] = '\0';
    adjust_view();
}

static void delete_forward(void) {
    if (g_cursor >= g_len) return;
    for (int i = g_cursor; i < g_len - 1; i++) g_text[i] = g_text[i + 1];
    g_len--;
    g_text[g_len] = '\0';
    adjust_view();
}

static void render(gui_window_t *win) {
    gui_clear(win, 0xFF141B24);

    gui_fill_rect(win, 0, 0, WIN_W, TOOLBAR_H, 0xFF243040);
    gui_fill_rect(win, 0, TOOLBAR_H - 1, WIN_W, 1, 0xFF394B5E);
    gui_draw_button(win,   6, 6, 64, 22, "Открыть",   0xFF2D5F9A, 0xFF64B5F6, 0xFFFFFFFF);
    gui_draw_button(win,  76, 6, 76, 22, "Сохранить", 0xFF254B36, 0xFF66BB6A, 0xFFE8F5E9);
    gui_draw_button(win, 158, 6, 48, 22, "Новый",     0xFF2A394A, 0xFF546E7A, 0xFFECEFF1);
    gui_draw_button(win, 212, 6, 48, 22, "Выход",     0xFF4A2528, 0xFFEF5350, 0xFFFFCDD2);

    gui_fill_rect(win, 6, 39, WIN_W - 12, 20, 0xFF0E141C);
    gui_draw_rect(win, 6, 39, WIN_W - 12, 20, g_path_edit ? 0xFFFFEE58 : 0xFF314357);
    char pbar[PATH_MAX + 24];
    size_t pos = 0;
    u_buf_reset(pbar, sizeof(pbar), &pos);
    u_buf_str(pbar, sizeof(pbar), &pos, g_path_edit ? "Путь: " : "Файл: ");
    u_buf_str(pbar, sizeof(pbar), &pos, g_path);
    if (g_path_edit) u_buf_str(pbar, sizeof(pbar), &pos, "_  [Enter - OK, Esc - отмена]");
    gui_draw_text(win, 12, 45, pbar, g_path_edit ? 0xFFFFEE58 : 0xFF90CAF9, 1);

    int row = 0, col = 0;
    for (int i = 0; i < g_len; i++) {
        char c = g_text[i];
        if (c == '\n') {
            if (row == g_view_row && row < g_view_row + VISIBLE_ROWS && i == g_cursor) {
                gui_fill_rect(win, 10, 64 + (row - g_view_row) * ROW_H, 6, 9, 0xFF64B5F6);
            }
            row++;
            col = 0;
            continue;
        }
        if (col >= MAX_COLS) { col = 0; row++; }
        if (row >= g_view_row && row < g_view_row + VISIBLE_ROWS) {
            int y = 64 + (row - g_view_row) * ROW_H;
            if (i == g_cursor) gui_fill_rect(win, 10 + col * 8, y, 7, 9, 0xFF64B5F6);
            gui_draw_char(win, 10 + col * 8, y, c, 0xFFECEFF1, 1);
        }
        col++;
        if (row >= g_view_row + VISIBLE_ROWS) break;
    }
    if (g_cursor >= g_len) {
        int row_end = row_of(g_len);
        if (row_end >= g_view_row && row_end < g_view_row + VISIBLE_ROWS) {
            gui_fill_rect(win, 10 + line_col(g_len) * 8,
                          64 + (row_end - g_view_row) * ROW_H, 6, 9, 0xFF64B5F6);
        }
    }
    if (g_len == 0) {
        gui_draw_text(win, 10, 64, "Пустой буфер. Введите текст.", 0xFF607D8B, 1);
    }

    gui_fill_rect(win, 0, WIN_H - 24, WIN_W, 24, 0xFF0E141C);
    gui_fill_rect(win, 0, WIN_H - 24, WIN_W, 1, 0xFF2C3E50);
    gui_draw_text(win, 8, WIN_H - 17, g_status, 0xFFCFD8DC, 1);
    char info[32];
    size_t ip = 0;
    u_buf_reset(info, sizeof(info), &ip);
    u_buf_str(info, sizeof(info), &ip, "Стр ");
    u_buf_u32(info, sizeof(info), &ip, (uint32_t)(row_of(g_cursor) + 1));
    u_buf_str(info, sizeof(info), &ip, "  ");
    u_buf_u32(info, sizeof(info), &ip, (uint32_t)g_len);
    u_buf_str(info, sizeof(info), &ip, " байт");
    gui_draw_text(win, WIN_W - 8 - (int)strlen(info) * 8, WIN_H - 17, info, 0xFF90A4AE, 1);

    gui_present(win);
}

static void commit_path(void) {
    g_path_edit = false;
    g_path[g_path_len] = '\0';
    if (g_path[0] != '/') strcpy(g_path, "/apps/note.txt");
    set_status("Путь изменён");
}

int main(void) {
    gui_window_t win;
    if (!gui_create_window(&win, 290, 70, WIN_W, WIN_H, "Текстовый редактор")) {
        return 1;
    }

    open_file(true);
    render(&win);

    win_event_t evt;
    while (sys_win_wait_event((uint32_t)win.id, &evt) > 0) {
        if (evt.type == WIN_EVT_CLOSE) {
            break;
        } else if (evt.type == WIN_EVT_MOUSE_DOWN && (evt.buttons & 1)) {
            if (gui_hit_rect(evt.x, evt.y, 6, 6, 64, 22)) {
                open_file(false);
            } else if (gui_hit_rect(evt.x, evt.y, 76, 6, 76, 22)) {
                save_file();
            } else if (gui_hit_rect(evt.x, evt.y, 158, 6, 48, 22)) {
                g_len = 0;
                g_cursor = 0;
                g_view_row = 0;
                g_text[0] = '\0';
                set_status("Новый файл");
            } else if (gui_hit_rect(evt.x, evt.y, 212, 6, 48, 22)) {
                break;
            } else if (gui_hit_rect(evt.x, evt.y, 6, 39, WIN_W - 12, 20)) {
                g_path_edit = true;
                g_path_len = (int)strlen(g_path);
            }
            render(&win);
        } else if (evt.type == WIN_EVT_KEY_DOWN) {
            if (g_path_edit) {
                if (evt.keycode == KEY_ESC) {
                    g_path_edit = false;
                } else if (evt.ascii == '\n') {
                    commit_path();
                } else if (evt.ascii == '\b') {
                    if (g_path_len > 0) g_path[--g_path_len] = '\0';
                } else if (evt.ascii >= 0x20 && evt.ascii <= 0x7E && g_path_len + 1 < PATH_MAX) {
                    g_path[g_path_len++] = evt.ascii;
                    g_path[g_path_len] = '\0';
                }
                render(&win);
                continue;
            }

            if (evt.keycode == KEY_ESC || evt.ascii == 27) {
                break;
            }

            if ((evt.modifiers & KBD_MOD_CTRL) && (evt.ascii == 's' || evt.ascii == 'S')) {
                save_file();
            } else if ((evt.modifiers & KBD_MOD_CTRL) && (evt.ascii == 'o' || evt.ascii == 'O')) {
                open_file(false);
            } else if ((evt.modifiers & KBD_MOD_CTRL) && (evt.ascii == 'p' || evt.ascii == 'P')) {
                g_path_edit = true;
                g_path_len = (int)strlen(g_path);
            } else if (evt.keycode == KEY_LEFT) {
                if (g_cursor > 0) g_cursor--;
                adjust_view();
            } else if (evt.keycode == KEY_RIGHT) {
                if (g_cursor < g_len) g_cursor++;
                adjust_view();
            } else if (evt.keycode == KEY_UP) {
                int c = g_cursor - 1;
                if (c < 0) c = 0;
                while (c > 0 && g_text[c - 1] != '\n') c--;
                g_cursor = c;
                adjust_view();
            } else if (evt.keycode == KEY_DOWN) {
                int c = g_cursor;
                while (c < g_len && g_text[c] != '\n') c++;
                if (c < g_len) {
                    c++;
                    int target = line_col(g_cursor);
                    while (c < g_len && target-- > 0 && g_text[c] != '\n') c++;
                    g_cursor = c;
                } else {
                    g_cursor = g_len;
                }
                adjust_view();
            } else if (evt.keycode == KEY_HOME) {
                while (g_cursor > 0 && g_text[g_cursor - 1] != '\n') g_cursor--;
                adjust_view();
            } else if (evt.keycode == KEY_END) {
                while (g_cursor < g_len && g_text[g_cursor] != '\n') g_cursor++;
                adjust_view();
            } else if (evt.keycode == KEY_DELETE) {
                delete_forward();
            } else if (evt.ascii == '\b') {
                delete_back();
            } else if (evt.ascii == '\n') {
                insert_char('\n');
            } else if (evt.ascii >= 0x20 && evt.ascii <= 0x7E) {
                insert_char(evt.ascii);
            } else {
                continue;
            }
            render(&win);
        }
    }

    gui_destroy_window(&win);
    return 0;
}
