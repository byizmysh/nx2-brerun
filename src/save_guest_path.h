#pragma once
#include <stdbool.h>
#include <stddef.h>

static inline bool iz_save_guest_path_valid(const char *path, size_t size) {
    if (!path || !size || path[0] != '/') return false;
    bool has_bytes = false, has_name = false;
    for (size_t i = 1; i < size && path[i]; ++i) {
        const char ch = path[i];
        if (ch == '/' || ch == '\\') {
            if (has_bytes && !has_name) return false;
            has_bytes = has_name = false;
        } else {
            has_bytes = true;
            has_name |= ch != '.' && ch != ' ';
        }
    }
    return !has_bytes || has_name;
}
