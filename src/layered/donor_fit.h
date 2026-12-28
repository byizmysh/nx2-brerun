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

#include <stdio.h>
typedef struct {
    uint32_t reserve, stack;
    uint8_t measured, attempted;
} BrDonorReading;

// Report the native resource limits only. Launch still checks availability,
// service access, save safety and the selected application again.
static inline int br_donor_summary(char *text, size_t room, BrDonorReading r,
                                   uint32_t reserve, uint32_t stack) {
    const int fit = !r.measured || (!reserve && !stack) ? IZ_DONOR_MEMORY_UNKNOWN :
        iz_donor_memory_fit(reserve, stack, r.reserve, r.stack);
    if (fit == IZ_DONOR_MEMORY_UNKNOWN) {
        snprintf(text, room, "%s", r.attempted ?
            "Memory unknown. X to retry the check." : "X to check stack and system reserve.");
    } else if (fit == IZ_DONOR_MEMORY_SMALL) {
        const int s = r.stack < stack;
        const uint32_t have = s ? r.stack : r.reserve, need = s ? stack : reserve;
        const unsigned scale = (have | need) % 1024 ? 1 : 1024;
        snprintf(text, room, "%s · %u available / %u %s needed%s", s ? "Stack" : "Reserve",
                 have / scale, need / scale, scale == 1 ? "B" : "KiB",
                 s && r.reserve < reserve ? " · Low reserve" : "");
    } else {
        snprintf(text, room, "Stack and reserve fit. Launch checks still apply.");
    }
    return fit;
}
