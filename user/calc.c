#include "libgui.h"
#include "uutil.h"

#define WIN_W 360
#define WIN_H 310
#define BTN_W 72
#define BTN_H 36
#define GRID_X 18
#define GRID_Y 92
#define STEP_X 80
#define STEP_Y 42

static const char key_labels[5][4][6] = {
    { "C",   "+/-",  "%",   "/" },
    { "7",   "8",    "9",   "*" },
    { "4",   "5",    "6",   "-" },
    { "1",   "2",    "3",   "+" },
    { "0",   "+/-",  "=",   "<-" }
};

static int32_t g_value = 0;
static int32_t g_accum = 0;
static int g_op = 0; /* 0 none, 1 +, 2 -, 3 *, 4 /, 5 % */
static bool g_entering = false;
static bool g_result = false;
static bool g_error = false;

static int32_t apply_op(int32_t a, int32_t b, int op, bool *ok) {
    *ok = true;
    switch (op) {
        case 1: return a + b;
        case 2: return a - b;
        case 3: return a * b;
        case 4:
            if (b == 0) { *ok = false; return 0; }
            return a / b;
        case 5:
            if (b == 0) { *ok = false; return 0; }
            return a % b;
        default: return b;
    }
}

static void clear_all(void) {
    g_value = 0;
    g_accum = 0;
    g_op = 0;
    g_entering = false;
    g_result = false;
    g_error = false;
}

static void input_digit(int d) {
    if (g_error || g_result) {
        clear_all();
    }
    if (!g_entering) {
        g_value = 0;
        g_entering = true;
    }
    if (g_value < 200000000L) {
        g_value = g_value * 10 + d;
    }
}

static void choose_op(int op) {
    if (g_error) return;
    if (g_op && g_entering) {
        bool ok = true;
        g_value = apply_op(g_accum, g_value, g_op, &ok);
        g_error = !ok;
    } else if (!g_entering && g_op == 0) {
        g_accum = g_value;
    }
    g_accum = g_error ? 0 : g_value;
    g_op = op;
    g_entering = false;
    g_result = false;
}

static void equals(void) {
    if (g_error || g_op == 0) {
        g_result = true;
        return;
    }
    bool ok = true;
    g_value = apply_op(g_accum, g_value, g_op, &ok);
    g_error = !ok;
    g_op = 0;
    g_accum = 0;
    g_entering = false;
    g_result = true;
}

static void backspace(void) {
    if (g_error || g_result) return;
    g_value /= 10;
    if (g_value == 0) g_entering = false;
}

static void toggle_sign(void) {
    if (g_error) return;
    g_value = -g_value;
    g_result = false;
    g_entering = true;
}

static void render(gui_window_t *win) {
    gui_clear(win, 0xFF161E28);

    gui_fill_rect(win, 0, 0, WIN_W, 30, 0xFF243040);
    gui_fill_rect(win, 0, 29, WIN_W, 1, 0xFF394B5E);
    gui_draw_text(win, 12, 10, "Калькулятор", 0xFFECEFF1, 1);

    gui_fill_rect(win, 12, 40, WIN_W - 24, 42, 0xFF0D131A);
    gui_draw_rect(win, 12, 40, WIN_W - 24, 42, 0xFF314357);

    char line[48];
    size_t pos = 0;
    if (g_error) {
        u_buf_reset(line, sizeof(line), &pos);
        u_buf_str(line, sizeof(line), &pos, "Ошибка: деление на ноль");
        gui_draw_text(win, 20, 46, line, 0xFFEF5350, 1);
    } else {
        u_buf_reset(line, sizeof(line), &pos);
        if (g_op) {
            u_buf_i32(line, sizeof(line), &pos, g_accum);
            u_buf_char(line, sizeof(line), &pos, ' ');
            u_buf_char(line, sizeof(line), &pos,
                       g_op == 1 ? '+' : g_op == 2 ? '-' : g_op == 3 ? '*' : g_op == 4 ? '/' : '%');
            u_buf_char(line, sizeof(line), &pos, ' ');
        }
        u_buf_i32(line, sizeof(line), &pos, g_value);
        int x = WIN_W - 20 - gui_text_width(line);
        if (x < 20) x = 20;
        gui_draw_text(win, x, 46, line, g_result ? 0xFF81C784 : 0xFFFFFFFF, 1);
    }

    for (int row = 0; row < 5; row++) {
        for (int col = 0; col < 4; col++) {
            int x = GRID_X + col * STEP_X;
            int y = GRID_Y + row * STEP_Y;
            const char *label = key_labels[row][col];
            uint32_t bg = 0xFF233040, border = 0xFF3B4E63, fg = 0xFFECEFF1;
            if (col == 3) { bg = 0xFF2D5F9A; border = 0xFF64B5F6; fg = 0xFFFFFFFF; }
            if (row == 0 && col == 0) { bg = 0xFF4A2528; border = 0xFFEF5350; fg = 0xFFFFCDD2; }
            if (row == 4 && col == 2) { bg = 0xFF254B36; border = 0xFF66BB6A; fg = 0xFFFFFFFF; }
            gui_draw_button(win, x, y, BTN_W, BTN_H, label, bg, border, fg);
        }
    }
    gui_present(win);
}

static void press_key(char key) {
    if (key >= '0' && key <= '9') input_digit(key - '0');
    else if (key == '+') choose_op(1);
    else if (key == '-') choose_op(2);
    else if (key == '*') choose_op(3);
    else if (key == '/') choose_op(4);
    else if (key == '%') choose_op(5);
    else if (key == '=' || key == '\n') equals();
    else if (key == '\b') backspace();
    else if (key == 'c' || key == 'C') clear_all();
    else if (key == 'p' || key == 'P') toggle_sign();
}

static void press_button(int row, int col) {
    const char *k = key_labels[row][col];
    if (k[0] >= '0' && k[0] <= '9') input_digit(k[0] - '0');
    else if (k[0] == 'C') clear_all();
    else if (k[0] == '+') { if (k[1] == '/') toggle_sign(); else choose_op(1); }
    else if (k[0] == '-') choose_op(2);
    else if (k[0] == '*') choose_op(3);
    else if (k[0] == '/') choose_op(4);
    else if (k[0] == '%') choose_op(5);
    else if (k[0] == '=') equals();
    else if (strcmp(k, "+/-") == 0) toggle_sign();
    else if (strcmp(k, "<-") == 0) backspace();
}

int main(void) {
    gui_window_t win;
    if (!gui_create_window(&win, 430, 90, WIN_W, WIN_H, "Калькулятор")) {
        return 1;
    }

    render(&win);

    win_event_t evt;
    while (sys_win_wait_event((uint32_t)win.id, &evt) > 0) {
        if (evt.type == WIN_EVT_CLOSE) {
            break;
        } else if (evt.type == WIN_EVT_MOUSE_DOWN && (evt.buttons & 1)) {
            for (int row = 0; row < 5; row++) {
                for (int col = 0; col < 4; col++) {
                    int x = GRID_X + col * STEP_X;
                    int y = GRID_Y + row * STEP_Y;
                    if (gui_hit_rect(evt.x, evt.y, x, y, BTN_W, BTN_H)) {
                        press_button(row, col);
                        render(&win);
                        row = 5;
                        break;
                    }
                }
            }
        } else if (evt.type == WIN_EVT_KEY_DOWN) {
            if (evt.keycode == KEY_ESC || evt.ascii == 27) break;
            press_key(evt.ascii);
            render(&win);
        }
    }

    gui_destroy_window(&win);
    return 0;
}
