#include "kbd.h"
#include "ps2.h"

static uint8_t mod_state = 0;

static const char scancode_map[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b', '\t',
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n', 0,  'a', 's',
    'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'','`', 0,   '\\','z', 'x', 'c', 'v',
    'b', 'n', 'm', ',', '.', '/', 0,   '*', 0,   ' ', 0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   '7', '8', '9', '-', '4', '5', '6', '+', '1',
    '2', '3', '0', '.', 0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0
};

static const char scancode_shift_map[128] = {
    0,   27,  '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b', '\t',
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n', 0,  'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0,   '|', 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', '<', '>', '?', 0,   '*', 0,   ' ', 0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   '7', '8', '9', '-', '4', '5', '6', '+', '1',
    '2', '3', '0', '.', 0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0
};

void kbd_init(void) {
    mod_state = 0;
}

uint8_t kbd_get_modifiers(void) {
    return mod_state;
}

static uint16_t translate_extended(uint8_t sc) {
    switch (sc) {
        case 0x1D: return KEY_RCTRL;
        case 0x38: return KEY_RALT;
        case 0x48: return KEY_UP;
        case 0x50: return KEY_DOWN;
        case 0x4B: return KEY_LEFT;
        case 0x4D: return KEY_RIGHT;
        case 0x47: return KEY_HOME;
        case 0x4F: return KEY_END;
        case 0x49: return KEY_PGUP;
        case 0x51: return KEY_PGDN;
        case 0x52: return KEY_INSERT;
        case 0x53: return KEY_DELETE;
        case 0x1C: return KEY_ENTER;
        case 0x35: return '/';
        default:   return KEY_NONE;
    }
}

static uint16_t translate_normal(uint8_t sc, char ascii) {
    switch (sc) {
        case 0x01: return KEY_ESC;
        case 0x0E: return KEY_BACKSPACE;
        case 0x0F: return KEY_TAB;
        case 0x1C: return KEY_ENTER;
        case 0x1D: return KEY_LCTRL;
        case 0x2A: return KEY_LSHIFT;
        case 0x36: return KEY_RSHIFT;
        case 0x38: return KEY_LALT;
        case 0x3A: return KEY_CAPSLOCK;
        case 0x3B: return KEY_F1;
        case 0x3C: return KEY_F2;
        case 0x3D: return KEY_F3;
        case 0x3E: return KEY_F4;
        case 0x3F: return KEY_F5;
        case 0x40: return KEY_F6;
        case 0x41: return KEY_F7;
        case 0x42: return KEY_F8;
        case 0x43: return KEY_F9;
        case 0x44: return KEY_F10;
        case 0x57: return KEY_F11;
        case 0x58: return KEY_F12;
        default:   return (uint16_t)(uint8_t)ascii;
    }
}

bool kbd_poll_event(kbd_event_t *out) {
    ps2_key_event_t raw;
    if (!ps2_keyboard_get_key(&raw)) {
        return false;
    }

    bool pressed = !raw.released;
    uint16_t keycode = KEY_NONE;
    char ascii = 0;

    if (raw.extended) {
        keycode = translate_extended(raw.scancode);
        if (keycode == KEY_ENTER) ascii = '\n';
        else if (keycode == '/') ascii = '/';

        if (keycode == KEY_RCTRL) {
            if (pressed) mod_state |= KBD_MOD_CTRL;
            else mod_state &= ~KBD_MOD_CTRL;
        } else if (keycode == KEY_RALT) {
            if (pressed) mod_state |= KBD_MOD_ALT;
            else mod_state &= ~KBD_MOD_ALT;
        }
    } else {
        uint8_t sc = raw.scancode & 0x7F;
        bool shift = (mod_state & KBD_MOD_SHIFT) != 0;
        bool caps = (mod_state & KBD_MOD_CAPS) != 0;

        char base_c = scancode_map[sc];
        char shift_c = scancode_shift_map[sc];
        if (base_c >= 'a' && base_c <= 'z') {
            ascii = (shift ^ caps) ? shift_c : base_c;
        } else {
            ascii = shift ? shift_c : base_c;
        }

        keycode = translate_normal(sc, ascii);

        if (keycode == KEY_LSHIFT || keycode == KEY_RSHIFT) {
            if (pressed) mod_state |= KBD_MOD_SHIFT;
            else mod_state &= ~KBD_MOD_SHIFT;
        } else if (keycode == KEY_LCTRL) {
            if (pressed) mod_state |= KBD_MOD_CTRL;
            else mod_state &= ~KBD_MOD_CTRL;
        } else if (keycode == KEY_LALT) {
            if (pressed) mod_state |= KBD_MOD_ALT;
            else mod_state &= ~KBD_MOD_ALT;
        } else if (keycode == KEY_CAPSLOCK && pressed) {
            mod_state ^= KBD_MOD_CAPS;
        }
    }

    if (out) {
        out->keycode = keycode;
        out->ascii = ascii;
        out->modifiers = mod_state;
        out->pressed = pressed;
    }
    return true;
}
