// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "overlay_surface.h"

enum { BR_HUD_SAMPLES=60, BR_HUD_PAGES=3,
       BR_HUD_PAGE=0xb0000, BR_HUD_POOL=BR_HUD_PAGE*BR_HUD_PAGES,
       BR_BLEND_PAGE=BR_STRIP_W*BR_HUD_H*4, BR_BLEND_POOL=BR_BLEND_PAGE*BR_HUD_PAGES,
       BR_SCREEN_W=1280, BR_SCREEN_H=720, BR_SCREEN_TILE=1024*128,
       BR_SCREEN_PAGE=(BR_SCREEN_W*BR_SCREEN_H+BR_SCREEN_TILE)*4+65536,
       BR_SCREEN_POOL=BR_SCREEN_PAGE*BR_HUD_PAGES };
typedef struct {
    uint64_t since, last;
    unsigned frames, fps, frame_ms, memory_mib, graphics_mib, graphics_limit;
    unsigned history[BR_HUD_SAMPLES], cursor;
    bool valid;
} BrMeter;

// Half-second buckets. The first frame starts the interval. A pause of
// several seconds starts a new sample instead of reporting a false 1 FPS.
static inline bool br_meter_tick(BrMeter *m, uint64_t ns) {
    if (!m->last || ns <= m->last || ns-m->last > UINT64_C(3000000000)) {
        m->since = m->last = ns;
        m->frames = 0;
        m->valid = false;
        return false;
    }
    m->last = ns;
    ++m->frames;
    const uint64_t elapsed = ns-m->since;
    if (elapsed < 500000000) return false;
    m->fps = (unsigned)(((uint64_t)m->frames * 1000000000 + elapsed/2)/elapsed);
    m->frame_ms = (unsigned)((elapsed/m->frames + 500000)/1000000);
    m->history[m->cursor] = m->fps;
    m->cursor = (m->cursor+1)%BR_HUD_SAMPLES;
    m->since = ns;
    m->frames = 0;
    m->valid = true;
    return true;
}

typedef struct {
    uint32_t *pixels;
    unsigned width, height;
    bool flip, bgra, ten_bit;
    unsigned pitch;
} BrPanel;

// Display pages are CPU-uncached. Convert the colour once before writing a
// span. Never read or convert a completed page in place (especially RGB10).
static inline uint32_t br_pixel(BrPanel p,uint32_t ink) {
    if (p.ten_bit) {
        const unsigned r=ink>>16 & 255, g=ink>>8 & 255, b=ink & 255;
        return 0xc0000000u | (r*1023/255) | ((g*1023/255)<<10) | ((b*1023/255)<<20);
    }
    if (!p.bgra) ink=(ink&255)<<16 | (ink&0xff00) | ((ink>>16)&255);
    return 0xff000000u|ink;
}

static inline void br_dot(BrPanel p, unsigned x, unsigned y, uint32_t rgb) {
    if (x>=p.width || y>=p.height) return;
    if (p.flip) y = p.height-1-y;
    p.pixels[y*(p.pitch?p.pitch:p.width)+x] = br_pixel(p,rgb);
}


_Static_assert(BR_HUD_W*BR_HUD_FULL_H*4<=BR_BLEND_PAGE,"Overlay exceeds transfer page");
_Static_assert(BR_BLEND_PAGE+65536<=BR_HUD_PAGE,"Keep graphics command storage separate");
