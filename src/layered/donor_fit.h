// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>

enum { IZ_DONOR_MEMORY_SMALL, IZ_DONOR_MEMORY_UNKNOWN, IZ_DONOR_MEMORY_FITS };
// Compares the reported native resources. A missing measurement is distinct from
// zero bytes. Preserve unknown or undersized candidates when no better donor exists.
static inline int iz_donor_memory_fit(uint32_t required_srs, uint32_t required_stack, int64_t srs, int64_t stack) {
    if ((required_srs && srs >= 0 && (uint64_t)srs < required_srs) ||
        (required_stack && stack >= 0 && (uint64_t)stack < required_stack)) return IZ_DONOR_MEMORY_SMALL;
    if ((required_srs && srs < 0) || (required_stack && stack < 0)) return IZ_DONOR_MEMORY_UNKNOWN;
    return IZ_DONOR_MEMORY_FITS;
}
