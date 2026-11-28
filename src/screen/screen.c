#include <stdarg.h>
#include <stdint.h>
#include "uart.h"
void putc(const char a) {
	serial_write(a);
}
void print(const char* a) {
	while (*a != '\0') {
		putc(*a);
		a++;
	}
}
static void print_uint_padded(uint64_t num, uint32_t base, int uppercase, int min_width, char pad_char) {
    char buf[65];
    int len = 0;
    const char *digits = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";

    if (num == 0) {
        buf[len++] = '0';
    } else {
        while (num > 0) {
            buf[len++] = digits[num % base];
            num /= base;
        }
    }

    while (len < min_width) {
        putc(pad_char);
        min_width--;
    }

    while (len > 0) {
        putc(buf[--len]);
    }
}

static void print_int_padded(int64_t num, int min_width, char pad_char) {
    uint64_t uval;

    if (num < 0) {
        putc('-');
        if (min_width > 0) min_width--;
        uval = (uint64_t)(-(num + 1)) + 1;
    } else {
        uval = (uint64_t)num;
    }

    print_uint_padded(uval, 10, 0, min_width, pad_char);
}

void printf(const char *fmt, ...) {
    if (!fmt) return;

    va_list args;
    va_start(args, fmt);

    while (*fmt) {
        if (*fmt != '%') {
            putc(*fmt++);
            continue;
        }

        fmt++;
        if (!*fmt) break;

        if (*fmt == '%') {
            putc('%');
            fmt++;
            continue;
        }

        char pad_char = ' ';
        if (*fmt == '0') {
            pad_char = '0';
            fmt++;
        }

        int min_width = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            min_width = min_width * 10 + (*fmt - '0');
            fmt++;
        }

        int is_64bit = 0;
        if (*fmt == 'l') {
            fmt++;
            if (*fmt == 'l') {
                fmt++;
            }
            is_64bit = 1;
        } else if (*fmt == 'z') {
            fmt++;
            is_64bit = 1;
        }

        switch (*fmt) {
        	case 'b': {
                int val = va_arg(args, int);
                const char *s = val ? "true" : "false";
                int slen = val ? 4 : 5;
                while (slen < min_width) {
                    putc(pad_char);
                    min_width--;
                }
                print(s);
                break;
            }
            case 'c': {
                char ch = (char)va_arg(args, int);
                putc(ch);
                break;
            }

            case 's': {
                const char *str = va_arg(args, const char *);
                print(str);
                break;
            }

            case 'd':
            case 'i': {
                int64_t val;
                if (is_64bit) {
                    val = va_arg(args, int64_t);
                } else {
                    val = (int64_t)va_arg(args, int);
                }
                print_int_padded(val, min_width, pad_char);
                break;
            }

            case 'u': {
                uint64_t val;
                if (is_64bit) {
                    val = va_arg(args, uint64_t);
                } else {
                    val = (uint64_t)va_arg(args, unsigned int);
                }
                print_uint_padded(val, 10, 0, min_width, pad_char);
                break;
            }

            case 'x': {
                uint64_t val;
                if (is_64bit) {
                    val = va_arg(args, uint64_t);
                } else {
                    val = (uint64_t)va_arg(args, unsigned int);
                }
                print_uint_padded(val, 16, 0, min_width, pad_char);
                break;
            }

            case 'X': {
                uint64_t val;
                if (is_64bit) {
                    val = va_arg(args, uint64_t);
                } else {
                    val = (uint64_t)va_arg(args, unsigned int);
                }
                print_uint_padded(val, 16, 1, min_width, pad_char);
                break;
            }

            case 'p': {
                uint64_t val = (uint64_t)va_arg(args, void *);
                print("0x");
                print_uint_padded(val, 16, 0, min_width ? min_width : 16, '0');
                break;
            }

            default: {
                putc('%');
                putc(*fmt);
                break;
            }
        }

        fmt++;
    }

    va_end(args);
}
