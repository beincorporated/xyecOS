#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define WM_MAX_WINDOWS     32
#define WM_TITLE_MAX       64
#define WM_EVENT_QUEUE_LEN 64
#define WM_TITLEBAR_H      24
#define WM_BORDER_W        2
#define WM_CLOSE_BTN_SIZE  16
#define WM_PANEL_H         24

#define WM_MAX_WIN_W       1280
#define WM_MAX_WIN_H       800

#define WIN_FLAG_VISIBLE   (1 << 0)
#define WIN_FLAG_NO_DECOR  (1 << 1)

typedef enum {
    WIN_EVT_NONE = 0,
    WIN_EVT_CLOSE,
    WIN_EVT_FOCUS,
    WIN_EVT_BLUR,
    WIN_EVT_MOUSE_MOVE,
    WIN_EVT_MOUSE_DOWN,
    WIN_EVT_MOUSE_UP,
    WIN_EVT_KEY_DOWN,
    WIN_EVT_KEY_UP
} win_event_type_t;

typedef struct {
    win_event_type_t type;
    uint32_t win_id;
    int32_t  x;
    int32_t  y;
    uint8_t  buttons;
    uint16_t keycode;
    char     ascii;
    uint8_t  modifiers;
} win_event_t;

typedef struct {
    int32_t  x;
    int32_t  y;
    uint32_t width;
    uint32_t height;
    uint32_t flags;
    const char *title;
    uint32_t *out_canvas;
} win_create_params_t;

void wm_init(void);
void wm_task(void);

int32_t wm_create_window(uint32_t owner_pid, int32_t x, int32_t y,
                         uint32_t width, uint32_t height,
                         const char *title, uint32_t flags,
                         uintptr_t *out_user_canvas);
int wm_destroy_window(uint32_t win_id, uint32_t caller_pid);
int wm_present_window(uint32_t win_id, uint32_t caller_pid);
int wm_set_title(uint32_t win_id, uint32_t caller_pid, const char *title);

int wm_poll_event(uint32_t win_id, uint32_t caller_pid, win_event_t *out_evt);
int wm_wait_event(uint32_t win_id, uint32_t caller_pid, win_event_t *out_evt);

void wm_on_task_exit(uint32_t pid);
