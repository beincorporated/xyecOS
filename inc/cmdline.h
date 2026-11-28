#pragma once
#include <stdbool.h>
#include <stddef.h>

bool cmdline_get(const char *cmdline, const char *key, char *out_val, size_t max_len);
