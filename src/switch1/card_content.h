// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "../game_card.h"
#include "../layered/switch_dlc.h"
#include <stdio.h>
#include <string.h>

static inline void br_card_content(IzGameCardDetails *out, const IzSwitchArchivePreview *meta,
                                   const IzDlcList *list) {
    bool patch = meta->update_version || meta->embedded_update;
    out->active_revision=(uint64_t)(patch ? meta->update_version : meta->base_version)+1;
    const char *kind = patch ? "Update" : "Base";
    char name[17] = {0};
    if (patch) memcpy(name, meta->update_display_version, 16);
    else if (meta->control_known) memcpy(name, meta->control + 0x3060, 16);
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (*p < 32 || *p > 126) { name[0] = 0; break; }
    if (*name) snprintf(out->active_version, sizeof out->active_version, "%s %s", kind, name);
    else snprintf(out->active_version, sizeof out->active_version, "%s v%u", kind,
                  patch ? meta->update_version : meta->base_version);
    if (!list || !list->count) return;
    unsigned enabled = 0;
    for (unsigned i = 0; i < list->count; ++i)
        if (patch && list->rows[i].enabled && !list->rows[i].duplicate) ++enabled;
    char old[sizeof out->profile];
    memcpy(old, out->profile, sizeof old);
    int n = snprintf(out->profile, sizeof out->profile, "DLC %u/%u%s", enabled, list->count,
                     patch ? "" : " (update off)");
    if (old[0] && n > 0 && n + 4 + strlen(old) < sizeof out->profile) {
        strcat(out->profile, "  / ");
        strcat(out->profile, old);
    }
}
