// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "bridge.h"

// Snapshot a page after loading and automatic slot selection, before input.
// The nested Saved data page must not discard edits on its parent.
typedef struct {
    IzLayeredSettings settings;
    unsigned automatic_slot_from;
    bool keep_prepared, active;
} IzSettingsDraft;

typedef enum { IZ_EDIT_NONE, IZ_EDIT_BACK, IZ_EDIT_SAVES, IZ_EDIT_OPTIONS } IzEditExit;
typedef struct {
    IzSettingsDraft launch, saves, defaults;
    IzEditExit pending;
    bool discard, failed;
} IzLayeredEdits;

static inline bool iz_settings_differ(const IzLayeredSettings *a, const IzLayeredSettings *b) {
    return a->donor!=b->donor || a->mode!=b->mode || a->method!=b->method ||
        a->slot!=b->slot || a->self_slot!=b->self_slot || a->whole!=b->whole ||
        a->ask!=b->ask || a->self!=b->self || a->ngc!=b->ngc || a->sdsaves!=b->sdsaves ||
        a->overlay32!=b->overlay32 || a->standin!=b->standin || a->gpu_mib!=b->gpu_mib ||
        a->pinned_donor!=b->pinned_donor || a->slot_selected!=b->slot_selected;
}
