// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "nup_check.h"
#include "nup_identity.h"
#include <stdio.h>
#include <stdlib.h>

// Called only for Diagnostics, after the ordinary index check. No file reads.
// Combine both ID prefixes by index but show the ID of the newest package.
static inline void br_collect_addons(const Nup *nup, uint64_t title, BrImageCheck *report) {
    report->addon_count = 0;
    if (!title || nup->package_count > NUP_PACKAGE_LIMIT) return;
    for (unsigned i = 0; i < nup->package_count; i++) {
        const NupPackage *p = &nup->packages[i];
        const unsigned index = nup_addon_index(p);
        if (!index || !br_nup_addon(title, p->id)) continue;
        unsigned j = 0;
        while (j < report->addon_count && (report->addons[j].id & 0xfff) < index) j++;
        BrCheckedAddon *row = report->addons + j;
        if (j == report->addon_count || (row->id & 0xfff) != index) {
            for (unsigned k = report->addon_count; k > j; --k) report->addons[k] = report->addons[k-1];
            ++report->addon_count;
            *row = (BrCheckedAddon){.id = p->id, .version = p->version};
        }
        if (p->version > row->version) row->id = p->id, row->version = p->version;
        ++row->layers;
        for (unsigned k = 0; k < i; k++) {
            const NupPackage *prev = &nup->packages[k];
            if (nup_addon_index(prev) == index && prev->version == p->version && p->romfs != prev->romfs &&
                br_nup_addon(title, prev->id)) row->conflict = true;
        }
    }
}

static inline char *br_addon_report(const BrImageCheck *report) {
    unsigned count = report->addon_count;
    if (!count || count > NUP_PACKAGE_LIMIT) return NULL;
    size_t cap = 256 + 80 * count;
    char *buffer = malloc(cap);
    if (!buffer) return NULL;
    int n = snprintf(buffer, cap, "\nBundled DLC    %u distinct add-ons    Limit %u\n%s"
                     "Index    Newest Title ID     Revision      Packages\n", count, NUP_ADDON_LIMIT,
                     count > NUP_ADDON_LIMIT ? "Too many add-ons. Turn off DLC before using Direct.\n" : "");
    if (n < 0 || (size_t)n >= cap) { free(buffer); return NULL; }
    size_t at = (size_t)n;
    for (unsigned i = 0; i < count; ++i) {
        const BrCheckedAddon *item = &report->addons[i];
        n = snprintf(buffer + at, cap - at, "%04u     %016llX    %-10u    %u%s\n",
            (unsigned)(item->id & 0xfff), (unsigned long long)item->id, (unsigned)item->version,
            (unsigned)item->layers, item->conflict ? "    Conflicting copies" : "");
        if (n < 0 || (size_t)n >= cap - at) { free(buffer); return NULL; }
        at += (size_t)n;
    }
    return buffer;
}
