// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "settings.h"
#include "launch_error.h"

// The initial heap is chosen before opening the NUP. Retry at most once
// for a measured shortfall. Explicit limits and malformed data never retry.
static inline unsigned iz_auto_bss_room(const IzLaunchError *report) {
    if (report->room != IZ_ROOM_DEFAULT_MIB || report->saved_budget ||
        (report->exefs.check != IZ_EXEFS_CHECK_TOTAL && report->exefs.check != IZ_EXEFS_CHECK_WORKSPACE) ||
        report->exefs.required <= report->exefs.available ||
        report->exefs.required > ((uint64_t)IZ_EXEFS_MAX_MIB << 20)) return 0;
    const unsigned mapped = (unsigned)((report->exefs.required + 0xfffff) >> 20);
    const unsigned room = (mapped + IZ_ROOM_OVERHEAD_MIB + 1u) & ~1u;
    return room > report->room && room <= IZ_ROOM_MAX_MIB ? room : 0;
}
