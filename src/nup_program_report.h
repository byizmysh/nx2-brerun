// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "nup_check.h"
#include <stdlib.h>
#include <stdio.h>

// Retain just the fields displayed after the worker closes the archive.
// Order by program and revision, independent of the order on disk.
static inline void br_collect_programs(const Nup *nup, const NupPackage *code,
                                      const NupPackage *const *layers, size_t count, BrImageCheck *report) {
    report->program_count = 0;
    if (nup->package_count > NUP_PACKAGE_LIMIT) return;
    for (unsigned i = 0; i < nup->package_count; i++) {
        const NupPackage *p = nup->packages + i;
        if (p->kind > 1) continue;
        bool included = false;
        for (size_t j = 0; j < count; j++) if (layers[j] == p) { included = true; break; }
        BrCheckedProgram row = {p->id, p->version, p->kind == 1, p->exefs != NUP_NONE,
                                p->romfs != NUP_NONE, included, p == code};
        unsigned at = report->program_count++;
        while (at) {
            BrCheckedProgram *prev = &report->programs[at - 1];
            if (prev->id < row.id || (prev->id == row.id && prev->version <= row.version)) break;
            report->programs[at--] = *prev;
        }
        report->programs[at] = row;
    }
}

static inline char *br_program_report(const BrImageCheck *report) {
    if (!report->program_count || report->program_count > NUP_PACKAGE_LIMIT) return NULL;
    const size_t cap = 128 + 96 * report->program_count;
    char *buffer = malloc(cap);
    if (!buffer) return NULL;
    int n = snprintf(buffer, cap, "\nProgram packages\nTitle ID          System    Index   Kind     Revision    ExeFS  RomFS  Role\n");
    if (n < 0 || (size_t)n >= cap) { free(buffer); return NULL; }
    size_t at = (size_t)n;
    for (unsigned i = 0; i < report->program_count; ++i) {
        const BrCheckedProgram *row = report->programs + i;
        unsigned gen = row->id >> 56;
        n = snprintf(buffer + at, cap - at, "%016llX  %-8s  %-6u  %-7s  %-10u  %-5s  %-5s  %s\n",
                     (unsigned long long)row->id, gen == 1 ? "Switch 1" : gen == 4 ? "Switch 2" : "Unknown",
                     (unsigned)(row->id & 15), row->update ? "Update" : "Base", (unsigned)row->version,
                     row->exefs ? "Yes" : "-", row->romfs ? "Yes" : "-",
                     row->selected ? "Executable" : row->included ? "Layer" : "Excluded");
        if (n < 0 || (size_t)n >= cap - at) { free(buffer); return NULL; }
        at += (size_t)n;
    }
    return buffer;
}
