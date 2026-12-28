// SPDX-License-Identifier: GPL-2.0-only
#include "font.h"
#ifdef BR_FONT_PAGES
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

// The two menu renderers are mutually exclusive and draw on the UI thread.
// Cache only pages actually drawn in this NRO. Direct starts a fresh NRO and
// reads HUD masks inline, so it never needs this cache. If malloc fails the
// scratch page is valid through the current draw; never cache a partial page.
const unsigned char *br_font_pixels(const unsigned char *entry) {
    static const uint32_t offsets[BR_FONT_PAGES + 1] = BR_FONT_OFFSETS;
    // FIFO, at most 1 MiB even after browsing the whole CJK collection.
    enum { capacity = 64 };
    static uint16_t slots[capacity], next;
    static unsigned char *cache[BR_FONT_PAGES];
    static unsigned char scratch[BR_FONT_PAGE_SIZE];
    static uint16_t lengths[BR_FONT_PAGES];
    uint32_t at;
    memcpy(&at, entry + 4, sizeof at);
    const unsigned bytes = ((unsigned)entry[10] * entry[11] + 1) / 2;
    if (!(at & 0x80000000u))
        return at <= offsets[0] && bytes <= offsets[0] - at ? iz_font + at : NULL;
    const unsigned id = (at >> 16) & 0x7fffu, pos = at & 0xffffu;
    if (id >= BR_FONT_PAGES) return NULL;
    unsigned char *pixels = cache[id];
    uLongf length = lengths[id];
    if (!pixels) {
        length = sizeof scratch;
        if (uncompress(scratch, &length, iz_font + offsets[id], offsets[id+1] - offsets[id]) != Z_OK)
            return NULL;
        pixels = slots[next] ? cache[slots[next] - 1] : NULL;
        if (pixels) cache[slots[next] - 1] = NULL;
        else pixels = malloc(sizeof scratch);
        if (pixels) {
            slots[next] = id + 1;
            next = (next + 1) % capacity;
            memcpy(pixels, scratch, length);
            lengths[id] = length;
            cache[id] = pixels;
        } else pixels = scratch;
    }
    return pos <= length && bytes <= length - pos ? pixels + pos : NULL;
}
#endif
