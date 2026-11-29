#include "wm.h"
#include "fb.h"
#include "ps2.h"
#include "kbd.h"
#include "pmm.h"
#include "vmm.h"
#include "heap.h"
#include "task.h"
#include "pit.h"
#include "locks.h"
#include "string.h"
#include "screen.h"

#define WM_KBUF_BASE      0xC8000000u
#define WM_KBUF_SLOT_SIZE 0x00400000u /* 4 MiB per window slot (32 slots = 128 MiB) */

typedef struct {
    bool     used;
    uint32_t id;
    uint32_t owner_pid;
    int32_t  x;
    int32_t  y;
    uint32_t width;
    uint32_t height;
    uint32_t flags;
    char     title[WM_TITLE_MAX];

    uint32_t  *k_canvas;
    uintptr_t  u_canvas;
    uintptr_t *phys_pages;
    size_t     num_pages;

    win_event_t events[WM_EVENT_QUEUE_LEN];
    uint16_t    evt_head;
    uint16_t    evt_tail;
} wm_window_t;

static wm_window_t windows[WM_MAX_WINDOWS];
static int z_order[WM_MAX_WINDOWS];
static int z_count = 0;

static uint32_t next_win_id = 1;
static uint32_t focused_win_id = 0;
static uint32_t dragging_win_id = 0;
static int32_t  drag_off_x = 0;
static int32_t  drag_off_y = 0;

static int32_t prev_mouse_x = -1;
static int32_t prev_mouse_y = -1;
static uint8_t prev_mouse_btns = 0;

static volatile bool wm_needs_redraw = true;
static spinlock_t wm_lock;

/* 12x16 arrow cursor (ARGB8888: 0=transparent, 0xFF000000=black, 0xFFFFFFFF=white) */
#define CURSOR_W 12
#define CURSOR_H 16
static const char *cursor_bitmap[CURSOR_H] = {
    "#...........",
    "##..........",
    "#X#.........",
    "#XX#........",
    "#XXX#.......",
    "#XXXX#......",
    "#XXXXX#.....",
    "#XXXXXX#....",
    "#XXXXXXX#...",
    "#XXXXXXXX#..",
    "#XXXXX#####.",
    "#XX#XX#.....",
    "#X#.#XX#....",
    "##..#XX#....",
    "#....#XX#...",
    ".....###...."
};
static uint32_t cursor_argb[CURSOR_W * CURSOR_H];

static void cursor_init_bitmap(void) {
    for (int y = 0; y < CURSOR_H; y++) {
        for (int x = 0; x < CURSOR_W; x++) {
            char c = cursor_bitmap[y][x];
            if (c == '#')      cursor_argb[y * CURSOR_W + x] = 0xFF000000u;
            else if (c == 'X') cursor_argb[y * CURSOR_W + x] = 0xFFFFFFFFu;
            else               cursor_argb[y * CURSOR_W + x] = 0x00000000u;
        }
    }
}

static int find_slot_by_id(uint32_t win_id) {
    if (win_id == 0) return -1;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        if (windows[i].used && windows[i].id == win_id) {
            return i;
        }
    }
    return -1;
}

static void win_frame_rect(const wm_window_t *w, int32_t *fx, int32_t *fy, int32_t *fw, int32_t *fh) {
    if (w->flags & WIN_FLAG_NO_DECOR) {
        *fx = w->x;
        *fy = w->y;
        *fw = (int32_t)w->width;
        *fh = (int32_t)w->height;
    } else {
        *fx = w->x;
        *fy = w->y;
        *fw = (int32_t)w->width + 2 * WM_BORDER_W;
        *fh = (int32_t)w->height + WM_TITLEBAR_H + 2 * WM_BORDER_W;
    }
}

static void win_client_origin(const wm_window_t *w, int32_t *cx, int32_t *cy) {
    if (w->flags & WIN_FLAG_NO_DECOR) {
        *cx = w->x;
        *cy = w->y;
    } else {
        *cx = w->x + WM_BORDER_W;
        *cy = w->y + WM_BORDER_W + WM_TITLEBAR_H;
    }
}

static void push_event_locked(wm_window_t *w, const win_event_t *evt) {
    uint16_t next_head = (w->evt_head + 1) % WM_EVENT_QUEUE_LEN;
    if (next_head == w->evt_tail) {
        /* Drop oldest event on overflow */
        w->evt_tail = (w->evt_tail + 1) % WM_EVENT_QUEUE_LEN;
    }
    w->events[w->evt_head] = *evt;
    w->evt_head = next_head;
    task_wake_by_pid(w->owner_pid);
}

static void set_focus_locked(uint32_t new_win_id) {
    if (focused_win_id == new_win_id) return;

    int old_slot = find_slot_by_id(focused_win_id);
    if (old_slot >= 0) {
        win_event_t blur = { .type = WIN_EVT_BLUR, .win_id = focused_win_id };
        push_event_locked(&windows[old_slot], &blur);
    }

    focused_win_id = new_win_id;

    int new_slot = find_slot_by_id(new_win_id);
    if (new_slot >= 0) {
        win_event_t focus = { .type = WIN_EVT_FOCUS, .win_id = new_win_id };
        push_event_locked(&windows[new_slot], &focus);
    }
    wm_needs_redraw = true;
}

static void bring_to_front_locked(int slot) {
    int pos = -1;
    for (int i = 0; i < z_count; i++) {
        if (z_order[i] == slot) {
            pos = i;
            break;
        }
    }
    if (pos < 0 || pos == z_count - 1) return;

    for (int i = pos; i < z_count - 1; i++) {
        z_order[i] = z_order[i + 1];
    }
    z_order[z_count - 1] = slot;
    wm_needs_redraw = true;
}

static void destroy_slot_locked(int slot) {
    wm_window_t *w = &windows[slot];
    if (!w->used) return;

    uint32_t old_id = w->id;
    if (dragging_win_id == old_id) {
        dragging_win_id = 0;
    }

    /* Remove from Z-order */
    for (int i = 0; i < z_count; i++) {
        if (z_order[i] == slot) {
            for (int j = i; j < z_count - 1; j++) {
                z_order[j] = z_order[j + 1];
            }
            z_count--;
            break;
        }
    }

    /* Update focus if this window was focused */
    if (focused_win_id == old_id) {
        focused_win_id = 0;
        if (z_count > 0) {
            int top_slot = z_order[z_count - 1];
            focused_win_id = windows[top_slot].id;
            win_event_t focus = { .type = WIN_EVT_FOCUS, .win_id = focused_win_id };
            push_event_locked(&windows[top_slot], &focus);
        }
    }

    /* Unmap user pages if task still exists */
    task_t *owner = task_find_by_pid(w->owner_pid);
    page_directory_t *owner_dir = owner ? owner->page_dir : NULL;

    for (size_t i = 0; i < w->num_pages; i++) {
        if (owner_dir && w->u_canvas) {
            vmm_unmap_page(owner_dir, w->u_canvas + i * 4096);
        }
        vmm_unmap_page(kernel_dir, (uintptr_t)w->k_canvas + i * 4096);
        if (w->phys_pages && w->phys_pages[i]) {
            pmm_free((void *)w->phys_pages[i]);
        }
    }

    if (w->phys_pages) {
        kfree(w->phys_pages);
    }

    memset(w, 0, sizeof(*w));
    wm_needs_redraw = true;
}

void wm_init(void) {
    memset(windows, 0, sizeof(windows));
    z_count = 0;
    next_win_id = 1;
    focused_win_id = 0;
    dragging_win_id = 0;
    wm_needs_redraw = true;
    spinlock_init(&wm_lock);
    kbd_init();
    cursor_init_bitmap();

    ps2_mouse_state_t ms;
    ps2_mouse_get_state(&ms);
    prev_mouse_x = ms.x;
    prev_mouse_y = ms.y;
    prev_mouse_btns = 0;

    printf("wm: оконный менеджер готов (%ux%u)\n",
           (unsigned int)fb_get_width(), (unsigned int)fb_get_height());
}

int32_t wm_create_window(uint32_t owner_pid, int32_t x, int32_t y,
                         uint32_t width, uint32_t height,
                         const char *title, uint32_t flags,
                         uintptr_t *out_user_canvas) {
    if (width == 0 || height == 0 || width > WM_MAX_WIN_W || height > WM_MAX_WIN_H) {
        return -1;
    }

    size_t byte_size = (size_t)width * (size_t)height * sizeof(uint32_t);
    size_t num_pages = (byte_size + 4095) / 4096;
    if (num_pages > (WM_KBUF_SLOT_SIZE / 4096)) {
        return -2;
    }

    task_t *owner = task_find_by_pid(owner_pid);
    if (!owner || !owner->page_dir) {
        return -3;
    }

    uintptr_t *phys_pages = (uintptr_t *)kmalloc(num_pages * sizeof(uintptr_t));
    if (!phys_pages) {
        return -4;
    }
    memset(phys_pages, 0, num_pages * sizeof(uintptr_t));

    for (size_t i = 0; i < num_pages; i++) {
        void *p = pmm_alloc();
        if (!p) {
            for (size_t j = 0; j < i; j++) {
                pmm_free((void *)phys_pages[j]);
            }
            kfree(phys_pages);
            return -5;
        }
        memset(p, 0, 4096);
        phys_pages[i] = (uintptr_t)p;
    }

    spinlock_acquire(&wm_lock);

    int slot = -1;
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        if (!windows[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        spinlock_release(&wm_lock);
        for (size_t i = 0; i < num_pages; i++) pmm_free((void *)phys_pages[i]);
        kfree(phys_pages);
        return -6;
    }

    uintptr_t u_virt = owner->next_shm_virt;
    if (u_virt == 0 || u_virt + num_pages * 4096 > USER_SHM_LIMIT) {
        spinlock_release(&wm_lock);
        for (size_t i = 0; i < num_pages; i++) pmm_free((void *)phys_pages[i]);
        kfree(phys_pages);
        return -7;
    }
    owner->next_shm_virt += num_pages * 4096;

    uintptr_t k_virt = WM_KBUF_BASE + (uintptr_t)slot * WM_KBUF_SLOT_SIZE;

    for (size_t i = 0; i < num_pages; i++) {
        vmm_map_page(kernel_dir, k_virt + i * 4096, phys_pages[i],
                     PAGE_PRESENT | PAGE_WRITABLE);
        vmm_map_page(owner->page_dir, u_virt + i * 4096, phys_pages[i],
                     PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER | PAGE_SHARED);
    }

    wm_window_t *w = &windows[slot];
    memset(w, 0, sizeof(*w));
    w->used = true;
    w->id = next_win_id++;
    w->owner_pid = owner_pid;
    w->x = x;
    w->y = (y < WM_PANEL_H && !(flags & WIN_FLAG_NO_DECOR)) ? WM_PANEL_H : y;
    w->width = width;
    w->height = height;
    w->flags = flags | WIN_FLAG_VISIBLE;
    w->k_canvas = (uint32_t *)k_virt;
    w->u_canvas = u_virt;
    w->phys_pages = phys_pages;
    w->num_pages = num_pages;

    if (title) {
        strncpy(w->title, title, WM_TITLE_MAX - 1);
        w->title[WM_TITLE_MAX - 1] = '\0';
    } else {
        strcpy(w->title, "Окно");
    }

    z_order[z_count++] = slot;
    set_focus_locked(w->id);
    wm_needs_redraw = true;

    int32_t created_id = (int32_t)w->id;
    if (out_user_canvas) {
        *out_user_canvas = u_virt;
    }

    spinlock_release(&wm_lock);
    return created_id;
}

int wm_destroy_window(uint32_t win_id, uint32_t caller_pid) {
    spinlock_acquire(&wm_lock);
    int slot = find_slot_by_id(win_id);
    if (slot < 0 || (caller_pid != 0 && windows[slot].owner_pid != caller_pid)) {
        spinlock_release(&wm_lock);
        return -1;
    }
    destroy_slot_locked(slot);
    spinlock_release(&wm_lock);
    return 0;
}

int wm_present_window(uint32_t win_id, uint32_t caller_pid) {
    spinlock_acquire(&wm_lock);
    int slot = find_slot_by_id(win_id);
    if (slot < 0 || (caller_pid != 0 && windows[slot].owner_pid != caller_pid)) {
        spinlock_release(&wm_lock);
        return -1;
    }
    wm_needs_redraw = true;
    spinlock_release(&wm_lock);
    return 0;
}

int wm_set_title(uint32_t win_id, uint32_t caller_pid, const char *title) {
    if (!title) return -1;
    spinlock_acquire(&wm_lock);
    int slot = find_slot_by_id(win_id);
    if (slot < 0 || (caller_pid != 0 && windows[slot].owner_pid != caller_pid)) {
        spinlock_release(&wm_lock);
        return -1;
    }
    strncpy(windows[slot].title, title, WM_TITLE_MAX - 1);
    windows[slot].title[WM_TITLE_MAX - 1] = '\0';
    wm_needs_redraw = true;
    spinlock_release(&wm_lock);
    return 0;
}

int wm_poll_event(uint32_t win_id, uint32_t caller_pid, win_event_t *out_evt) {
    if (!out_evt) return -1;

    spinlock_acquire(&wm_lock);
    int slot = find_slot_by_id(win_id);
    if (slot < 0 || (caller_pid != 0 && windows[slot].owner_pid != caller_pid)) {
        spinlock_release(&wm_lock);
        return -1;
    }

    wm_window_t *w = &windows[slot];
    if (w->evt_head == w->evt_tail) {
        spinlock_release(&wm_lock);
        return 0;
    }

    *out_evt = w->events[w->evt_tail];
    w->evt_tail = (w->evt_tail + 1) % WM_EVENT_QUEUE_LEN;
    spinlock_release(&wm_lock);
    return 1;
}

int wm_wait_event(uint32_t win_id, uint32_t caller_pid, win_event_t *out_evt) {
    if (!out_evt) return -1;

    for (;;) {
        spinlock_acquire(&wm_lock);
        int slot = find_slot_by_id(win_id);
        if (slot < 0 || (caller_pid != 0 && windows[slot].owner_pid != caller_pid)) {
            spinlock_release(&wm_lock);
            return -1;
        }

        wm_window_t *w = &windows[slot];
        if (w->evt_head != w->evt_tail) {
            *out_evt = w->events[w->evt_tail];
            w->evt_tail = (w->evt_tail + 1) % WM_EVENT_QUEUE_LEN;
            spinlock_release(&wm_lock);
            return 1;
        }

        /* Block atomically with wm_lock released after state transition */
        if (current_task) {
            current_task->state = TASK_WAITING;
        }
        spinlock_release(&wm_lock);
        schedule();
    }
}

void wm_on_task_exit(uint32_t pid) {
    if (pid == 0) return;

    spinlock_acquire(&wm_lock);
    for (int i = 0; i < WM_MAX_WINDOWS; i++) {
        if (windows[i].used && windows[i].owner_pid == pid) {
            destroy_slot_locked(i);
        }
    }
    spinlock_release(&wm_lock);
}

static void wm_process_mouse_locked(int32_t mx, int32_t my, uint8_t btns) {
    bool moved = (mx != prev_mouse_x || my != prev_mouse_y);
    uint8_t pressed_mask = btns & ~prev_mouse_btns;
    uint8_t released_mask = prev_mouse_btns & ~btns;

    if (moved || pressed_mask || released_mask) {
        wm_needs_redraw = true;
    }

    if (dragging_win_id != 0) {
        int dslot = find_slot_by_id(dragging_win_id);
        if (dslot < 0 || !(btns & 1)) {
            dragging_win_id = 0;
        } else if (moved) {
            windows[dslot].x = mx - drag_off_x;
            windows[dslot].y = my - drag_off_y;
            if (windows[dslot].y < WM_PANEL_H) {
                windows[dslot].y = WM_PANEL_H;
            }
            wm_needs_redraw = true;
        }
        prev_mouse_x = mx;
        prev_mouse_y = my;
        prev_mouse_btns = btns;
        return;
    }

    /* Hit-test windows top to bottom */
    int hit_slot = -1;
    for (int i = z_count - 1; i >= 0; i--) {
        int slot = z_order[i];
        wm_window_t *w = &windows[slot];
        if (!(w->flags & WIN_FLAG_VISIBLE)) continue;

        int32_t fx, fy, fw, fh;
        win_frame_rect(w, &fx, &fy, &fw, &fh);
        if (mx >= fx && mx < fx + fw && my >= fy && my < fy + fh) {
            hit_slot = slot;
            break;
        }
    }

    if (hit_slot >= 0) {
        wm_window_t *w = &windows[hit_slot];
        bool has_decor = !(w->flags & WIN_FLAG_NO_DECOR);
        int32_t fx, fy, fw, fh;
        win_frame_rect(w, &fx, &fy, &fw, &fh);

        if (pressed_mask & 1) {
            bring_to_front_locked(hit_slot);
            set_focus_locked(w->id);

            if (has_decor && my >= fy + WM_BORDER_W && my < fy + WM_BORDER_W + WM_TITLEBAR_H) {
                /* Check close button [X] in top-right of titlebar */
                int32_t btn_x = fx + fw - WM_BORDER_W - WM_CLOSE_BTN_SIZE - 4;
                int32_t btn_y = fy + WM_BORDER_W + (WM_TITLEBAR_H - WM_CLOSE_BTN_SIZE) / 2;
                if (mx >= btn_x && mx < btn_x + WM_CLOSE_BTN_SIZE &&
                    my >= btn_y && my < btn_y + WM_CLOSE_BTN_SIZE) {
                    win_event_t close_evt = { .type = WIN_EVT_CLOSE, .win_id = w->id };
                    push_event_locked(w, &close_evt);
                    prev_mouse_x = mx;
                    prev_mouse_y = my;
                    prev_mouse_btns = btns;
                    return;
                }

                /* Start dragging */
                dragging_win_id = w->id;
                drag_off_x = mx - w->x;
                drag_off_y = my - w->y;
                prev_mouse_x = mx;
                prev_mouse_y = my;
                prev_mouse_btns = btns;
                return;
            }
        }

        /* Client area coordinates */
        int32_t cx, cy;
        win_client_origin(w, &cx, &cy);
        if (mx >= cx && mx < cx + (int32_t)w->width &&
            my >= cy && my < cy + (int32_t)w->height) {
            int32_t lx = mx - cx;
            int32_t ly = my - cy;

            if (moved) {
                win_event_t evt = {
                    .type = WIN_EVT_MOUSE_MOVE,
                    .win_id = w->id,
                    .x = lx, .y = ly,
                    .buttons = btns
                };
                push_event_locked(w, &evt);
            }
            if (pressed_mask) {
                win_event_t evt = {
                    .type = WIN_EVT_MOUSE_DOWN,
                    .win_id = w->id,
                    .x = lx, .y = ly,
                    .buttons = pressed_mask
                };
                push_event_locked(w, &evt);
            }
            if (released_mask) {
                win_event_t evt = {
                    .type = WIN_EVT_MOUSE_UP,
                    .win_id = w->id,
                    .x = lx, .y = ly,
                    .buttons = released_mask
                };
                push_event_locked(w, &evt);
            }
        }
    }

    prev_mouse_x = mx;
    prev_mouse_y = my;
    prev_mouse_btns = btns;
}

static void wm_process_keyboard_locked(void) {
    kbd_event_t ke;
    while (kbd_poll_event(&ke)) {
        /* Global Alt+Tab: cycle windows */
        if (ke.pressed && ke.keycode == KEY_TAB && (ke.modifiers & KBD_MOD_ALT)) {
            if (z_count > 1) {
                int bottom = z_order[0];
                bring_to_front_locked(bottom);
                set_focus_locked(windows[bottom].id);
            }
            continue;
        }

        int fslot = find_slot_by_id(focused_win_id);
        if (fslot >= 0) {
            win_event_t evt = {
                .type = ke.pressed ? WIN_EVT_KEY_DOWN : WIN_EVT_KEY_UP,
                .win_id = focused_win_id,
                .keycode = ke.keycode,
                .ascii = ke.ascii,
                .modifiers = ke.modifiers
            };
            push_event_locked(&windows[fslot], &evt);
        }
    }
}

static void wm_compose_to_backbuffer_locked(int32_t mx, int32_t my) {
    uint32_t scr_w = fb_get_width();
    uint32_t scr_h = fb_get_height();

    /* Desktop background */
    fb_draw_rect_rgb(0, WM_PANEL_H, (int32_t)scr_w, (int32_t)scr_h - WM_PANEL_H, 0x1E2A38);

    /* Top bar */
    fb_draw_rect_rgb(0, 0, (int32_t)scr_w, WM_PANEL_H, 0x121820);
    fb_draw_rect_rgb(0, WM_PANEL_H - 1, (int32_t)scr_w, 1, 0x2C3E50);
    fb_draw_string_clipped(10, 4, 0, 0, 140, WM_PANEL_H, "xyecOS", 0x64B5F6, 0, true);

    int fslot = find_slot_by_id(focused_win_id);
    if (fslot >= 0) {
        fb_draw_string_clipped(160, 4, 160, 0, (int32_t)scr_w - 320, WM_PANEL_H,
                               windows[fslot].title, 0xECEFF1, 0, true);
    }
    if (scr_w > 220) {
        fb_draw_string_clipped((int32_t)scr_w - 160, 4, (int32_t)scr_w - 170, 0, 160, WM_PANEL_H,
                               "Alt+Tab - окна", 0x90A4AE, 0, true);
    }

    /* Windows bottom to top */
    for (int i = 0; i < z_count; i++) {
        wm_window_t *w = &windows[z_order[i]];
        if (!(w->flags & WIN_FLAG_VISIBLE)) continue;

        bool focused = (w->id == focused_win_id);
        int32_t fx, fy, fw, fh;
        win_frame_rect(w, &fx, &fy, &fw, &fh);

        if (!(w->flags & WIN_FLAG_NO_DECOR)) {
            /* Drop shadow */
            fb_draw_rect_rgb(fx + 4, fy + 4, fw, fh, 0x0E141B);

            /* Outer border */
            uint32_t border_col = focused ? 0x4A90E2 : 0x3E4C5E;
            fb_draw_rect_outline(fx, fy, fw, fh, border_col, WM_BORDER_W);

            /* Titlebar */
            uint32_t title_col = focused ? 0x2D5F9A : 0x2A3441;
            int32_t tx = fx + WM_BORDER_W;
            int32_t ty = fy + WM_BORDER_W;
            int32_t tw = fw - 2 * WM_BORDER_W;
            fb_draw_rect_rgb(tx, ty, tw, WM_TITLEBAR_H, title_col);

            /* Title text */
            int32_t btn_x = fx + fw - WM_BORDER_W - WM_CLOSE_BTN_SIZE - 4;
            int32_t btn_y = ty + (WM_TITLEBAR_H - WM_CLOSE_BTN_SIZE) / 2;
            fb_draw_string_clipped(tx + 8, ty + 4, tx + 4, ty,
                                   btn_x - tx - 8, WM_TITLEBAR_H,
                                   w->title, focused ? 0xFFFFFF : 0xB0BEC5, 0, true);

            /* Close button [X] */
            fb_draw_rect_rgb(btn_x, btn_y, WM_CLOSE_BTN_SIZE, WM_CLOSE_BTN_SIZE, 0xD9534F);
            fb_draw_string_clipped(btn_x + 4, btn_y, btn_x, btn_y,
                                   WM_CLOSE_BTN_SIZE, WM_CLOSE_BTN_SIZE,
                                   "X", 0xFFFFFF, 0, true);
        }

        /* Client canvas */
        int32_t cx, cy;
        win_client_origin(w, &cx, &cy);
        fb_blit_argb32(cx, cy, (int32_t)w->width, (int32_t)w->height,
                       w->k_canvas, (int32_t)w->width, false);
    }

    /* Mouse cursor on top */
    fb_blit_argb32(mx, my, CURSOR_W, CURSOR_H, cursor_argb, CURSOR_W, true);
}

void wm_task(void) {
    for (;;) {
        ps2_mouse_state_t ms;
        ps2_mouse_get_state(&ms);
        uint8_t btns = (ms.left_button ? 1 : 0) |
                       (ms.right_button ? 2 : 0) |
                       (ms.middle_button ? 4 : 0);

        bool do_swap = false;

        spinlock_acquire(&wm_lock);
        wm_process_mouse_locked(ms.x, ms.y, btns);
        wm_process_keyboard_locked();

        if (wm_needs_redraw) {
            wm_compose_to_backbuffer_locked(ms.x, ms.y);
            wm_needs_redraw = false;
            do_swap = true;
        }
        spinlock_release(&wm_lock);

        if (do_swap) {
            fb_swap();
        }

        task_sleep(16);
    }
}
