#include "libgui.h"
#include "uutil.h"

#define WIN_W 560
#define WIN_H 400
#define OUTPUT_ROWS 21
#define LINE_CAP 104
#define INPUT_CAP 96
#define HISTORY_MAX 12

static char g_lines[OUTPUT_ROWS][LINE_CAP];
static int g_line_head = 0;
static int g_line_count = 0;
static char g_cur_path[96] = "/";
static char g_input[INPUT_CAP];
static int g_input_len = 0;
static char g_history[HISTORY_MAX][INPUT_CAP];
static int g_history_count = 0;
static int g_history_pos = -1;

static void print_line(const char *s) {
    if (!s) return;
    if (g_line_count == OUTPUT_ROWS) {
        g_line_head = (g_line_head + 1) % OUTPUT_ROWS;
        g_line_count--;
    }
    int idx = (g_line_head + g_line_count) % OUTPUT_ROWS;
    size_t pos = 0;
    u_buf_reset(g_lines[idx], LINE_CAP, &pos);
    u_buf_str(g_lines[idx], LINE_CAP, &pos, s);
    g_line_count++;
}

static void print_num(const char *prefix, uint32_t value, const char *suffix) {
    char buf[LINE_CAP];
    size_t pos = 0;
    u_buf_reset(buf, sizeof(buf), &pos);
    u_buf_str(buf, sizeof(buf), &pos, prefix);
    u_buf_u32(buf, sizeof(buf), &pos, value);
    u_buf_str(buf, sizeof(buf), &pos, suffix);
    print_line(buf);
}

static void join_path(const char *dir, const char *name, char *out, size_t cap) {
    size_t pos = 0;
    u_buf_reset(out, cap, &pos);
    if (name[0] == '/') {
        u_buf_str(out, cap, &pos, name);
        return;
    }
    if (strcmp(dir, "/") == 0) u_buf_char(out, cap, &pos, '/');
    else { u_buf_str(out, cap, &pos, dir); u_buf_char(out, cap, &pos, '/'); }
    u_buf_str(out, cap, &pos, name);
}

static void next_token(const char **p, char *out, size_t cap) {
    const char *s = *p;
    while (*s == ' ' || *s == '\t') s++;
    size_t n = 0;
    while (*s && *s != ' ' && *s != '\t' && n + 1 < cap) {
        out[n++] = *s++;
    }
    out[n] = '\0';
    *p = s;
}

static void skip_spaces(const char **p) {
    while (**p == ' ' || **p == '\t') (*p)++;
}

static void cmd_ls(const char *args) {
    char path[96];
    next_token(&args, path, sizeof(path));
    if (path[0] == '\0') strcpy(path, g_cur_path);
    else join_path(g_cur_path, path, path, sizeof(path));

    fs_dir_entry_t entries[48];
    uint32_t count = 0;
    int r = sys_fs_read_dir(path, entries, 48, &count);
    if (r != 0) {
        print_line("Ошибка чтения каталога");
        return;
    }
    for (uint32_t i = 0; i < count; i++) {
        char line[LINE_CAP];
        size_t pos = 0;
        u_buf_reset(line, sizeof(line), &pos);
        u_buf_str(line, sizeof(line), &pos, entries[i].is_dir ? "<ПАПКА> " : "<ФАЙЛ>  ");
        u_buf_str(line, sizeof(line), &pos, entries[i].name);
        if (!entries[i].is_dir) {
            while (pos < 40) u_buf_char(line, sizeof(line), &pos, ' ');
            u_buf_bytes_human(line, sizeof(line), &pos, entries[i].size);
        }
        print_line(line);
    }
    print_num("Элементов: ", count, "");
}

static void cmd_cat(const char *args) {
    char name[96];
    next_token(&args, name, sizeof(name));
    if (name[0] == '\0') { print_line("Использование: cat <файл>"); return; }
    char path[128];
    join_path(g_cur_path, name, path, sizeof(path));
    static char buf[2048];
    uint32_t sz = 0;
    int r = sys_fs_read_file(path, buf, sizeof(buf) - 1, &sz);
    if (r != 0) { print_line("Ошибка чтения файла"); return; }
    buf[sz] = '\0';
    char line[LINE_CAP];
    size_t pos = 0;
    for (uint32_t i = 0; i <= sz; i++) {
        if (buf[i] == '\n' || buf[i] == '\0') {
            line[pos] = '\0';
            print_line(line);
            pos = 0;
            if (buf[i] == '\0') break;
        } else if (pos + 1 < LINE_CAP) {
            line[pos++] = buf[i];
        }
    }
}

static void cmd_cd(const char *args) {
    char name[96];
    next_token(&args, name, sizeof(name));
    if (name[0] == '\0') { strcpy(g_cur_path, "/"); return; }
    char path[96];
    join_path(g_cur_path, name, path, sizeof(path));
    fs_dir_entry_t e;
    if (sys_fs_stat(path, &e) == 0 && e.is_dir) {
        strcpy(g_cur_path, path);
    } else {
        print_line("Каталог не найден");
    }
}

static void cmd_mkdir(const char *args) {
    char name[96];
    next_token(&args, name, sizeof(name));
    if (name[0] == '\0') { print_line("Использование: mkdir <имя>"); return; }
    char path[128];
    join_path(g_cur_path, name, path, sizeof(path));
    int r = sys_fs_mkdir(path);
    print_line(r == 0 ? "Каталог создан" : "Ошибка создания каталога");
}

static void cmd_rm(const char *args) {
    char name[96];
    next_token(&args, name, sizeof(name));
    if (name[0] == '\0') { print_line("Использование: rm <имя>"); return; }
    char path[128];
    join_path(g_cur_path, name, path, sizeof(path));
    fs_dir_entry_t e;
    int r = (sys_fs_stat(path, &e) == 0 && e.is_dir) ? sys_fs_rmdir(path) : sys_fs_delete_file(path);
    print_line(r == 0 ? "Удалено" : "Ошибка удаления");
}

static void cmd_write(const char *args) {
    char name[96];
    next_token(&args, name, sizeof(name));
    skip_spaces(&args);
    if (name[0] == '\0') { print_line("Использование: write <имя> <текст>"); return; }
    char path[128];
    join_path(g_cur_path, name, path, sizeof(path));
    int r = sys_fs_write_file(path, args, (uint32_t)strlen(args));
    print_line(r == 0 ? "Файл записан" : "Ошибка записи файла");
}

static void cmd_df(void) {
    fs_info_t info;
    if (sys_fs_info(&info) != 0) { print_line("Файловая система не смонтирована"); return; }
    char line[LINE_CAP];
    size_t pos = 0;
    u_buf_reset(line, sizeof(line), &pos);
    u_buf_str(line, sizeof(line), &pos, info.dev_name);
    u_buf_str(line, sizeof(line), &pos, " (FAT");
    u_buf_u32(line, sizeof(line), &pos, info.fat_type);
    u_buf_str(line, sizeof(line), &pos, ") кластеров: ");
    u_buf_u32(line, sizeof(line), &pos, info.total_clusters);
    u_buf_str(line, sizeof(line), &pos, ", свободно: ");
    u_buf_u32(line, sizeof(line), &pos, info.free_clusters);
    print_line(line);
}

static void cmd_disks(void) {
    int count = sys_disk_count();
    print_num("Устройств: ", (uint32_t)count, "");
    for (int i = 0; i < count; i++) {
        disk_info_t d;
        if (sys_disk_get_info((uint32_t)i, &d) != 0) continue;
        char line[LINE_CAP];
        size_t pos = 0;
        u_buf_reset(line, sizeof(line), &pos);
        u_buf_str(line, sizeof(line), &pos, d.name);
        u_buf_str(line, sizeof(line), &pos, d.is_partition ? " раздел" : " диск");
        u_buf_str(line, sizeof(line), &pos, d.read_only ? " ТЧ" : " РЗ");
        u_buf_str(line, sizeof(line), &pos, " ");
        u_buf_bytes_human(line, sizeof(line), &pos, d.total_sectors * (uint64_t)d.sector_size);
        print_line(line);
    }
}

static void cmd_help(void) {
    print_line("Команды:");
    print_line("  help        - этот список");
    print_line("  ls [путь]   - список файлов");
    print_line("  cd [путь]   - сменить каталог");
    print_line("  pwd         - текущий путь");
    print_line("  cat <файл>  - показать файл");
    print_line("  write <имя> <текст> - создать файл");
    print_line("  mkdir <имя> - создать каталог");
    print_line("  rm <имя>    - удалить файл или каталог");
    print_line("  df          - файловая система");
    print_line("  disks       - накопители");
    print_line("  run <путь>  - запустить приложение");
    print_line("  clear       - очистить экран");
    print_line("  ver         - версия");
}

static void execute(const char *cmd) {
    const char *p = cmd;
    char name[32];
    next_token(&p, name, sizeof(name));
    skip_spaces(&p);

    if (name[0] == '\0') return;
    if (strcmp(name, "help") == 0 || strcmp(name, "?") == 0) cmd_help();
    else if (strcmp(name, "ls") == 0) cmd_ls(p);
    else if (strcmp(name, "cd") == 0) cmd_cd(p);
    else if (strcmp(name, "pwd") == 0) print_line(g_cur_path);
    else if (strcmp(name, "cat") == 0) cmd_cat(p);
    else if (strcmp(name, "write") == 0) cmd_write(p);
    else if (strcmp(name, "mkdir") == 0) cmd_mkdir(p);
    else if (strcmp(name, "rm") == 0) cmd_rm(p);
    else if (strcmp(name, "df") == 0) cmd_df();
    else if (strcmp(name, "disks") == 0) cmd_disks();
    else if (strcmp(name, "clear") == 0) {
        g_line_head = 0;
        g_line_count = 0;
    }
    else if (strcmp(name, "ver") == 0) print_line("xyecOS 0.0 (i386)");
    else if (strcmp(name, "run") == 0) {
        char path[128];
        next_token(&p, path, sizeof(path));
        if (path[0] == '\0') print_line("Использование: run <путь>");
        else print_num("Запущено, pid=", (uint32_t)sys_spawn(path), "");
    }
    else {
        char line[LINE_CAP];
        size_t pos = 0;
        u_buf_reset(line, sizeof(line), &pos);
        u_buf_str(line, sizeof(line), &pos, "Неизвестная команда: ");
        u_buf_str(line, sizeof(line), &pos, name);
        print_line(line);
    }
}

static void submit(void) {
    g_input[g_input_len] = '\0';
    if (g_history_count < HISTORY_MAX) {
        strcpy(g_history[g_history_count], g_input);
        g_history_count++;
    } else {
        for (int i = 0; i < HISTORY_MAX - 1; i++) strcpy(g_history[i], g_history[i + 1]);
        strcpy(g_history[HISTORY_MAX - 1], g_input);
    }
    g_history_pos = -1;

    char prompt[LINE_CAP];
    size_t pos = 0;
    u_buf_reset(prompt, sizeof(prompt), &pos);
    u_buf_str(prompt, sizeof(prompt), &pos, g_cur_path);
    u_buf_str(prompt, sizeof(prompt), &pos, "> ");
    u_buf_str(prompt, sizeof(prompt), &pos, g_input);
    print_line(prompt);
    execute(g_input);
    g_input_len = 0;
    g_input[0] = '\0';
}

static void recall_history(int delta) {
    if (g_history_count == 0) return;
    if (g_history_pos < 0) {
        g_history_pos = delta > 0 ? 0 : g_history_count - 1;
    } else {
        g_history_pos += delta;
        if (g_history_pos < 0) g_history_pos = 0;
        if (g_history_pos >= g_history_count) g_history_pos = g_history_count - 1;
    }
    g_input_len = (int)strlen(g_history[g_history_pos]);
    if (g_input_len >= INPUT_CAP) g_input_len = INPUT_CAP - 1;
    memcpy(g_input, g_history[g_history_pos], (size_t)g_input_len);
    g_input[g_input_len] = '\0';
}

static void render(gui_window_t *win) {
    gui_clear(win, 0xFF0E141C);

    for (int i = 0; i < g_line_count; i++) {
        int idx = (g_line_head + i) % OUTPUT_ROWS;
        gui_draw_text(win, 8, 8 + i * 16, g_lines[idx], 0xFFCFD8DC, 1);
    }

    gui_fill_rect(win, 0, WIN_H - 44, WIN_W, 44, 0xFF161E28);
    gui_fill_rect(win, 0, WIN_H - 44, WIN_W, 1, 0xFF314357);

    char line[LINE_CAP];
    size_t pos = 0;
    u_buf_reset(line, sizeof(line), &pos);
    u_buf_str(line, sizeof(line), &pos, g_cur_path);
    u_buf_str(line, sizeof(line), &pos, "> ");
    u_buf_str(line, sizeof(line), &pos, g_input);
    gui_draw_text(win, 8, WIN_H - 30, line, 0xFFECEFF1, 1);
    int caret_x = 8 + gui_text_width(g_cur_path) + 16 + g_input_len * 8;
    gui_fill_rect(win, caret_x, WIN_H - 30, 6, 9, 0xFF64B5F6);
    gui_draw_text(win, 8, WIN_H - 14, "Alt+Tab - окна, Esc - выход", 0xFF607D8B, 1);

    gui_present(win);
}

int main(void) {
    gui_window_t win;
    if (!gui_create_window(&win, 70, 70, WIN_W, WIN_H, "Терминал")) {
        return 1;
    }

    print_line("xyecOS 0.0 - терминал");
    print_line("Введите help для списка команд.");
    render(&win);

    win_event_t evt;
    while (sys_win_wait_event((uint32_t)win.id, &evt) > 0) {
        if (evt.type == WIN_EVT_CLOSE) {
            break;
        } else if (evt.type == WIN_EVT_KEY_DOWN) {
            if (evt.keycode == KEY_ESC) {
                break;
            } else if (evt.ascii == '\n') {
                submit();
                render(&win);
            } else if (evt.ascii == '\b') {
                if (g_input_len > 0) g_input[--g_input_len] = '\0';
                render(&win);
            } else if (evt.keycode == KEY_UP) {
                recall_history(-1);
                render(&win);
            } else if (evt.keycode == KEY_DOWN) {
                recall_history(1);
                render(&win);
            } else if (evt.ascii >= 0x20 && evt.ascii <= 0x7E && g_input_len + 1 < INPUT_CAP) {
                g_input[g_input_len++] = evt.ascii;
                g_input[g_input_len] = '\0';
                render(&win);
            }
        }
    }

    gui_destroy_window(&win);
    return 0;
}
