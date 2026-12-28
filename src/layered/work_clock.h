// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdio.h>

typedef struct {
    unsigned count;
    struct { uint64_t start; char title[80]; } stage[24];
} BrWorkClock;

static inline void br_work_stage(BrWorkClock *clock, const char *label, uint64_t ms) {
    if (!label || !*label) return;
    if (clock->count && !strcmp(clock->stage[clock->count-1].title, label)) return;
    unsigned pos = clock->count < 24 ? clock->count++ : 23;
    clock->stage[pos].start = ms;
    snprintf(clock->stage[pos].title, sizeof clock->stage[pos].title, "%s", label);
}

static inline void br_work_line(const BrWorkClock *clock, uint64_t ms, char *out, size_t size) {
    const unsigned pos = clock->count ? clock->count - 1 : 0;
    if (!clock->count || ms < 500 || ms < clock->stage[pos].start) { if (size) *out = 0; return; }
    uint64_t elapsed = ms - clock->stage[pos].start;
    snprintf(out,size,"%s   ·   %llu.%u s",clock->stage[pos].title,
        (unsigned long long)(elapsed / 1000), (unsigned)(elapsed % 1000) / 100);
}
