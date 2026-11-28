#include "cmdline.h"
#include "string.h"

static bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

bool cmdline_get(const char *cmdline, const char *key, char *out_val, size_t max_len) {
    if (!cmdline || !key || !key[0]) return false;

    size_t key_len = strlen(key);
    const char *p = cmdline;

    while (*p) {
        while (*p && is_space(*p)) p++;
        if (!*p) break;

        const char *tok_start = p;
        while (*p && !is_space(*p)) p++;
        const char *tok_end = p;

        size_t tok_len = (size_t)(tok_end - tok_start);

        if (tok_len >= key_len && strncmp(tok_start, key, key_len) == 0) {
            if (tok_len == key_len) {
                if (out_val && max_len > 0) out_val[0] = '\0';
                return true;
            }
            if (tok_start[key_len] == '=') {
                if (out_val && max_len > 0) {
                    const char *val_start = tok_start + key_len + 1;
                    size_t val_len = (size_t)(tok_end - val_start);
                    if (val_len >= max_len) val_len = max_len - 1;

                    memcpy(out_val, val_start, val_len);
                    out_val[val_len] = '\0';
                }
                return true;
            }
        }
    }

    return false;
}
