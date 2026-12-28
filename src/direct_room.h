// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "settings.h"
#include "launch_error.h"
#include "direct_session_report.h"

// A hint can optimize the next preparation, never override its size checks.
// Use the former padding in the checksummed 64-bit session record.
enum { IZ_ROOM_HINT = 0x42520000, IZ_ROOM_FIT = 0x42530000 };
static inline unsigned iz_room_hint(uint64_t bytes) {
    if (!bytes || bytes > ((uint64_t)IZ_EXEFS_MAX_MIB << 20)) return 0;
    const unsigned mib = (unsigned)((bytes + 0xfffff) >> 20);
    const unsigned room = (mib + IZ_ROOM_OVERHEAD_MIB + IZ_ROOM_STEP - 1) & ~(IZ_ROOM_STEP-1);
    return IZ_ROOM_HINT | (room < IZ_ROOM_AUTO_MIN ? IZ_ROOM_AUTO_MIN : room);
}

// Keep the original, untrimmed estimate in the record. Repeated launches
// cannot ratchet it down. The credit may only come from the 96 MiB transient
// copy, never from the fixed allowance for other loader services.
static inline bool iz_room_representative(const BrRun *r) {
    return !r->classic && r->host && r->seconds >= 12 && r->samples >= 180 &&
           (r->timing & 65535) && r->read_bytes && !r->read_errors && r->state != BR_RUN_FAULT;
}

static inline uint32_t iz_measured_hint(const BrRun *r, uint64_t least_free,
                                        unsigned allocated, bool fitted) {
    const unsigned hint = r->room_hint & 0xffff;
    const unsigned credit = fitted ? IZ_ROOM_STEP : 0;
    if ((r->room_hint & 0xffff0000u) != IZ_ROOM_HINT || !iz_room_representative(r) ||
        hint < IZ_ROOM_AUTO_MIN + IZ_ROOM_STEP || hint != allocated + credit ||
        least_free < ((uint64_t)(128 - credit) << 20)) return r->room_hint;
    return IZ_ROOM_FIT | hint;
}

static inline unsigned iz_direct_initial_room(const char *self, uint64_t title, bool *automatic,
                                             uint64_t host, bool *fitted) {
    *automatic = *fitted = false;
    const unsigned room = iz_game_room(self, title);
    if (!title || room != IZ_ROOM_DEFAULT_MIB || iz_game_exefs_budget(self, title)) return room;
    unsigned manual = 0;
    IzLearnedMemory learned = {0};
    iz_direct_memory_settings(self, title, &manual, &learned);
    if (manual || learned.enabled) return room;
    *automatic = true;
    // First launch: allow the minimum mapped set and one extra staging step.
    // The next launch uses the observed maximum of mappings and decode workspace.
    char dir[832];
    if (iz_game_data_path(self, title, dir, sizeof dir)) {
        bool consecutive;
        const BrRun prev = br_run_read_checked(dir, title & ~UINT64_C(0xfff), false, &consecutive);
        const unsigned hint = prev.room_hint & 0xffff;
        const unsigned kind = prev.room_hint & 0xffff0000u;
        if ((kind == IZ_ROOM_HINT || kind == IZ_ROOM_FIT) && hint >= IZ_ROOM_AUTO_MIN &&
            hint <= IZ_ROOM_MAX_MIB && !(hint % IZ_ROOM_STEP)) {
            *fitted = consecutive && kind == IZ_ROOM_FIT && prev.host == host && iz_room_representative(&prev) &&
                      hint >= IZ_ROOM_AUTO_MIN + IZ_ROOM_STEP;
            return *fitted ? hint - IZ_ROOM_STEP : hint;
        }
    }
    return IZ_ROOM_AUTO_MIN + IZ_ROOM_STEP;
}

static inline bool iz_room_automatic(const IzLaunchError *report) {
    return !report->saved_budget && (report->room == IZ_ROOM_DEFAULT_MIB ||
           (report->room_auto && report->room >= IZ_ROOM_AUTO_MIN && report->room <= IZ_ROOM_MAX_MIB));
}

// The initial heap is chosen before opening the game. A larger measured
// requirement can cause one reload. Manual limits and invalid data never retry.
static inline unsigned iz_auto_bss_room(const IzLaunchError *report) {
    if (!iz_room_automatic(report) ||
        (report->exefs.check != IZ_EXEFS_CHECK_TOTAL && report->exefs.check != IZ_EXEFS_CHECK_WORKSPACE) ||
        report->exefs.required <= report->exefs.available ||
        report->exefs.required > ((uint64_t)IZ_EXEFS_MAX_MIB << 20)) return 0;
    const unsigned mapped = (unsigned)((report->exefs.required + 0xfffff) >> 20);
    const unsigned room = (mapped + IZ_ROOM_OVERHEAD_MIB + 1u) & ~1u;
    if (room <= report->room || room > IZ_ROOM_MAX_MIB) return 0;
    // A retry has an explicit room larger than the legacy automatic default.
    return room <= IZ_ROOM_DEFAULT_MIB ? IZ_ROOM_DEFAULT_MIB + 2 : room;
}
