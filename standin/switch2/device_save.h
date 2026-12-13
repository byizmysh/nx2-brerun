// SPDX-License-Identifier: GPL-2.0-only
// This SD slot is separate from system save data. A device save has no
// account ID, so it gets its own directory shared only inside this slot.
#pragma once
#include <stdint.h>

static inline int brerun_save_kind(uint64_t title, uint64_t owner, unsigned space, unsigned type,
                                  unsigned rank, unsigned index, uint64_t lo, uint64_t hi) {
    if ((title >> 56) != 4 || (owner && owner != title) || space != 1 || rank || index) return 0;
    if (type == 1 && (lo | hi)) return 1;
    if (type == 3 && !(lo | hi)) return 3;
    return 0;
}

static inline int brerun_save_root(char *out, unsigned capacity, const volatile char *dir,
                                  unsigned limit, uint64_t lo, uint64_t hi) {
    unsigned n = 0;
    if (!limit || dir[0] != '/') return 0;
    while (n < limit && dir[n]) ++n;
    if (n == limit || dir[n-1] == '/' || n >= capacity || capacity - n < ((lo | hi) ? 34u : 8u))
        return 0;
    for (unsigned i = 0; i < n; ++i) out[i] = dir[i];
    out[n++] = '/';
    if (!(lo | hi)) {
        const char shared[] = "device";
        for (unsigned i = 0; i < sizeof shared; ++i) out[n+i] = shared[i];
    } else {
        for (int half = 0; half < 2; ++half)
            for (int shift = 60; shift >= 0; shift -= 4)
                out[n++] = "0123456789abcdef"[((half ? lo : hi) >> shift) & 15];
        out[n] = 0;
    }
    return 1;
}
