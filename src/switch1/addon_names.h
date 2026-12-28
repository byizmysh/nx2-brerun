// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <string.h>

// DLC folders use decimal indices. Only the low twelve bits are an index.
static inline unsigned br_addon_number(const char *name, const char *suffix) {
    unsigned index = 0;
    for (int i = 0; i < 4; ++i) {
        if (name[i] < '0' || name[i] > '9') return 0;
        index = index * 10 + (unsigned)(name[i] - '0');
    }
    return index <= 4095 && !strcmp(name + 4, suffix) ? index : 0;
}
