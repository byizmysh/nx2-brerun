// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// A render target is optional. Refuse a driver response that cannot be
// represented inside the existing pool, including padding before the target.
static inline uint64_t br_render_offset(uint64_t used,uint64_t size,uint64_t align,uint64_t capacity) {
    if (!size || !align || (align&(align-1)) || align>capacity || used>capacity) return UINT64_MAX;
    uint64_t pad=(-used)&(align-1);
    if (pad>capacity-used || size>capacity-used-pad) return UINT64_MAX;
    return used+pad;
}

// Pause only the requested high resolution. The saved setting is retained.
// A native-size change must not retry a rejected height every few frames.
static inline int br_render_reject(int chosen,int requested,int applied,int full,int refused) {
    if (chosen!=requested || requested<=720) return 0;
    return (full && applied==requested) || refused==requested ? requested : 0;
}

static inline int br_render_layout_ok(int levels,int samples) {
    // At most 14 mip levels for the renderer's existing 8192px limit.
    return levels>=0 && levels<=14 && samples>=0 && samples<=16 &&
        (samples==0 || !(samples&(samples-1)));
}
