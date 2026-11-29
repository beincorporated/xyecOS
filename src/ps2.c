#include "ps2.h"
#include "io.h"
#include "idt.h"
#include "pic.h"
#include <stdint.h>
#include <stdbool.h>

#define PS2_DATA_PORT       0x60
#define PS2_STATUS_PORT     0x64
#define PS2_COMMAND_PORT    0x64

#define PS2_STATUS_OUTPUT_BUFFER_FULL 0x01
#define PS2_STATUS_INPUT_BUFFER_FULL  0x02
#define PS2_STATUS_MOUSE_DATA         0x20

#define PS2_TIMEOUT 100000

/* External framebuffer dimensions */
extern uint32_t fb_width;
extern uint32_t fb_height;

/* External PIC helper */
extern void pic_unmask(uint8_t irq);

/* PS/2 Mouse State */
static ps2_mouse_state_t mouse_state = {
    .x = 0,
    .y = 0,
    .left_button = false,
    .right_button = false,
    .middle_button = false
};

static uint8_t mouse_cycle = 0;
static uint8_t mouse_bytes[3] = {0, 0, 0};

/* PS/2 Keyboard State */
#define KEYBOARD_BUFFER_SIZE 256
static ps2_key_event_t keyboard_buffer[KEYBOARD_BUFFER_SIZE];
static uint16_t kb_buf_head = 0;
static uint16_t kb_buf_tail = 0;
static volatile uint8_t last_scancode = 0;
static bool kb_extended = false;

static inline uint32_t ps2_irq_save(void) {
    uint32_t eflags;
    __asm__ volatile ("pushf; pop %0; cli" : "=r"(eflags) : : "memory");
    return eflags;
}

static inline void ps2_irq_restore(uint32_t eflags) {
    __asm__ volatile ("push %0; popf" : : "r"(eflags) : "memory");
}

static inline void ps2_wait_write(void) {
    uint32_t timeout = PS2_TIMEOUT;
    while ((inb(PS2_STATUS_PORT) & PS2_STATUS_INPUT_BUFFER_FULL) && --timeout) {
        io_wait();
    }
}

static inline void ps2_wait_read(void) {
    uint32_t timeout = PS2_TIMEOUT;
    while (!(inb(PS2_STATUS_PORT) & PS2_STATUS_OUTPUT_BUFFER_FULL) && --timeout) {
        io_wait();
    }
}

static void ps2_write_command(uint8_t cmd) {
    ps2_wait_write();
    outb(PS2_COMMAND_PORT, cmd);
}

static uint8_t ps2_read_data(void) {
    ps2_wait_read();
    return inb(PS2_DATA_PORT);
}

static void ps2_write_data(uint8_t data) {
    ps2_wait_write();
    outb(PS2_DATA_PORT, data);
}

static void ps2_mouse_write(uint8_t write) {
    ps2_write_command(0xD4);
    ps2_write_data(write);
}

static uint8_t ps2_mouse_read(void) {
    return ps2_read_data();
}

/* Mouse IRQ12 Handler */
void ps2_mouse_irq_handler(void) {
    uint8_t status = inb(PS2_STATUS_PORT);
    if (!(status & PS2_STATUS_OUTPUT_BUFFER_FULL)) {
        return;
    }

    uint8_t data = inb(PS2_DATA_PORT);

    if (!(status & PS2_STATUS_MOUSE_DATA)) {
        return;
    }

    switch (mouse_cycle) {
        case 0:
            /* First byte must have bit 3 set to 1 */
            if (data & 0x08) {
                mouse_bytes[0] = data;
                mouse_cycle = 1;
            }
            break;
        case 1:
            mouse_bytes[1] = data;
            mouse_cycle = 2;
            break;
        case 2:
            mouse_bytes[2] = data;
            mouse_cycle = 0;

            /* Check overflow bits (discard packet if overflow occurred) */
            if ((mouse_bytes[0] & 0x40) || (mouse_bytes[0] & 0x80)) {
                break;
            }

            int32_t rel_x = (int32_t)mouse_bytes[1];
            int32_t rel_y = (int32_t)mouse_bytes[2];

            /* Sign extension according to bit 4 (X) and bit 5 (Y) */
            if (mouse_bytes[0] & 0x10) {
                rel_x |= ~0xFF;
            }
            if (mouse_bytes[0] & 0x20) {
                rel_y |= ~0xFF;
            }

            /* In PS/2 mouse protocol, +rel_y is moving upwards, so invert for screen coordinates */
            mouse_state.x += rel_x;
            mouse_state.y -= rel_y;

            /* Keep coordinates within fb_width and fb_height */
            int32_t max_x = (fb_width > 0) ? (int32_t)(fb_width - 1) : 0;
            int32_t max_y = (fb_height > 0) ? (int32_t)(fb_height - 1) : 0;

            if (mouse_state.x < 0) {
                mouse_state.x = 0;
            } else if (mouse_state.x > max_x) {
                mouse_state.x = max_x;
            }

            if (mouse_state.y < 0) {
                mouse_state.y = 0;
            } else if (mouse_state.y > max_y) {
                mouse_state.y = max_y;
            }

            mouse_state.left_button   = (mouse_bytes[0] & 0x01) != 0;
            mouse_state.right_button  = (mouse_bytes[0] & 0x02) != 0;
            mouse_state.middle_button = (mouse_bytes[0] & 0x04) != 0;
            break;
    }
}

/* Keyboard IRQ1 Handler */
void ps2_keyboard_irq_handler(void) {
    uint8_t status = inb(PS2_STATUS_PORT);
    if (!(status & PS2_STATUS_OUTPUT_BUFFER_FULL)) {
        return;
    }

    uint8_t scancode = inb(PS2_DATA_PORT);

    /* If it was mouse data, ignore here */
    if (status & PS2_STATUS_MOUSE_DATA) {
        return;
    }

    last_scancode = scancode;

    if (scancode == 0xE0) {
        kb_extended = true;
        return;
    }

    bool ext = kb_extended;
    kb_extended = false;

    bool released = (scancode & 0x80) != 0;
    uint8_t key = scancode & 0x7F;

    uint16_t next_head = (kb_buf_head + 1) % KEYBOARD_BUFFER_SIZE;
    if (next_head != kb_buf_tail) {
        keyboard_buffer[kb_buf_head].scancode = key;
        keyboard_buffer[kb_buf_head].released = released;
        keyboard_buffer[kb_buf_head].extended = ext;
        kb_buf_head = next_head;
    }
}

void ps2_mouse_get_state(ps2_mouse_state_t *state) {
    if (state) {
        uint32_t flags = ps2_irq_save();
        *state = mouse_state;
        ps2_irq_restore(flags);
    }
}

int32_t ps2_mouse_get_x(void) {
    return mouse_state.x;
}

int32_t ps2_mouse_get_y(void) {
    return mouse_state.y;
}

bool ps2_mouse_is_left_pressed(void) {
    return mouse_state.left_button;
}

bool ps2_mouse_is_right_pressed(void) {
    return mouse_state.right_button;
}

bool ps2_mouse_is_middle_pressed(void) {
    return mouse_state.middle_button;
}

bool ps2_keyboard_get_key(ps2_key_event_t *event) {
    uint32_t flags = ps2_irq_save();
    if (kb_buf_head == kb_buf_tail) {
        ps2_irq_restore(flags);
        return false;
    }
    if (event) {
        *event = keyboard_buffer[kb_buf_tail];
    }
    kb_buf_tail = (kb_buf_tail + 1) % KEYBOARD_BUFFER_SIZE;
    ps2_irq_restore(flags);
    return true;
}

uint8_t ps2_keyboard_get_last_scancode(void) {
    return last_scancode;
}

void ps2_init(void) {
    /* 1. Flush output buffer */
    while (inb(PS2_STATUS_PORT) & PS2_STATUS_OUTPUT_BUFFER_FULL) {
        inb(PS2_DATA_PORT);
    }

    /* 2. Enable auxiliary mouse device */
    ps2_write_command(0xA8);

    /* 3. Read controller configuration byte */
    ps2_write_command(0x20);
    uint8_t status = ps2_read_data();

    /* Enable IRQ1 (bit 0), IRQ12 (bit 1), enable clock lines (bits 4, 5 to 0) */
    status |= (1 << 0) | (1 << 1);
    status &= ~((1 << 4) | (1 << 5));

    /* 4. Write back configuration byte */
    ps2_write_command(0x60);
    ps2_write_data(status);

    /* 5. Set mouse default settings */
    ps2_mouse_write(0xF6);
    ps2_mouse_read(); /* acknowledge (0xFA) */

    /* 6. Enable mouse packet streaming */
    ps2_mouse_write(0xF4);
    ps2_mouse_read(); /* acknowledge (0xFA) */

    /* 7. Reset mouse position to center of screen if fb available */
    if (fb_width > 0 && fb_height > 0) {
        mouse_state.x = (int32_t)(fb_width / 2);
        mouse_state.y = (int32_t)(fb_height / 2);
    } else {
        mouse_state.x = 0;
        mouse_state.y = 0;
    }
    mouse_cycle = 0;

    /* 8. Connect handlers to IRQ1 and IRQ12 */
    irq_install_handler(1, ps2_keyboard_irq_handler);
    irq_install_handler(12, ps2_mouse_irq_handler);

    /* 9. Unmask IRQ1, IRQ12 and IRQ2 (cascade) in PIC */
    pic_unmask(1);
    pic_unmask(2);
    pic_unmask(12);
}
