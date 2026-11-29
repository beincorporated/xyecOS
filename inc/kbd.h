#pragma once
#include <stdint.h>
#include <stdbool.h>

#define KBD_MOD_SHIFT (1 << 0)
#define KBD_MOD_CTRL  (1 << 1)
#define KBD_MOD_ALT   (1 << 2)
#define KBD_MOD_CAPS  (1 << 3)

typedef enum {
    KEY_NONE = 0,
    KEY_ESC = 27,
    KEY_BACKSPACE = 8,
    KEY_TAB = 9,
    KEY_ENTER = '\n',
    KEY_SPACE = ' ',

    /* Virtual non-ASCII keys (>= 256) */
    KEY_LSHIFT = 256,
    KEY_RSHIFT,
    KEY_LCTRL,
    KEY_RCTRL,
    KEY_LALT,
    KEY_RALT,
    KEY_CAPSLOCK,
    KEY_F1,
    KEY_F2,
    KEY_F3,
    KEY_F4,
    KEY_F5,
    KEY_F6,
    KEY_F7,
    KEY_F8,
    KEY_F9,
    KEY_F10,
    KEY_F11,
    KEY_F12,
    KEY_UP,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_PGUP,
    KEY_PGDN,
    KEY_INSERT,
    KEY_DELETE
} kbd_keycode_t;

typedef struct {
    uint16_t keycode;
    char     ascii;
    uint8_t  modifiers;
    bool     pressed;
} kbd_event_t;

void kbd_init(void);
bool kbd_poll_event(kbd_event_t *out);
uint8_t kbd_get_modifiers(void);
