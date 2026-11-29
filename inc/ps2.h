#pragma once
#include <stdint.h>
#include <stdbool.h>

/* Mouse state */
typedef struct {
    int32_t x;
    int32_t y;
    bool left_button;
    bool right_button;
    bool middle_button;
} ps2_mouse_state_t;

/* Keyboard event / state */
typedef struct {
    uint8_t scancode;
    bool released;
    bool extended;
} ps2_key_event_t;

/* Initialization */
void ps2_init(void);

/* Mouse access */
void ps2_mouse_get_state(ps2_mouse_state_t *state);
int32_t ps2_mouse_get_x(void);
int32_t ps2_mouse_get_y(void);
bool ps2_mouse_is_left_pressed(void);
bool ps2_mouse_is_right_pressed(void);
bool ps2_mouse_is_middle_pressed(void);

/* Keyboard access */
bool ps2_keyboard_get_key(ps2_key_event_t *event);
uint8_t ps2_keyboard_get_last_scancode(void);

/* Handlers (installed into irq_install_handler, can also be called directly) */
void ps2_keyboard_irq_handler(void);
void ps2_mouse_irq_handler(void);
