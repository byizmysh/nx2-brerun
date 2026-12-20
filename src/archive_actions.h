// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "archive_inventory.h"
#include "switch_archive.h"

enum { BR_PREPARE=1, BR_CONVERT=2, BR_PARTS=4 };
static inline unsigned br_archive_actions(const IzLibraryEntry *e,bool excluded,bool busy) {
    if (!e || busy || excluded || e->directory || e->incomplete || e->loose || !e->bytes ||
        iz_library_update_file(e->name) || iz_library_addon_file(e->name)) return 0;
    if (e->nup) return BR_PREPARE|BR_PARTS;
    if (!e->switch1 || !e->title_id || (e->title_id&0xfff)) return 0;
    IzArchiveKind kind=iz_archive_kind(e->name,NULL);
    if (kind!=IZ_ARCHIVE_XCI && kind!=IZ_ARCHIVE_NSP && kind!=IZ_ARCHIVE_NSZ) return 0;
    return BR_PREPARE | (kind==IZ_ARCHIVE_NSZ && !e->collection ? BR_CONVERT : 0) |
           (e->collection ? 0 : BR_PARTS);
}
