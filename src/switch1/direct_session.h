// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>

// Nothing here requests an exit or treats presentation as video playback.
enum { BR_SESSION_OK, BR_VIDEO_STALLED, BR_POOL_REFUSED };
typedef struct {
    uint64_t since_ms;
    uint32_t frames;
    unsigned candidate, advances, active;
} BrDirectSession;

// Only the existing writer drives this state. Slow starts, a menu pause,
// a missing observation or an isolated decoder reply must not qualify.
static inline unsigned br_session_step(BrDirectSession *s,uint64_t ms,uint32_t frames,
                                       bool video_stalled,bool pool_refused) {
    const unsigned issue=pool_refused ? BR_POOL_REFUSED : video_stalled ? BR_VIDEO_STALLED : BR_SESSION_OK;
    if (!issue || issue!=s->candidate || ms<s->since_ms || frames<s->frames) {
        *s=(BrDirectSession){.since_ms=ms,.frames=frames,.candidate=issue};
    } else if (frames>s->frames) {
        s->frames=frames;
        if (s->advances<4) ++s->advances;
        if (s->advances>=4 && ms-s->since_ms>=8000) s->active=issue;
    }
    return s->active;
}

unsigned br_session_alert(void);
unsigned br_session_banner(void);
void br_session_dismiss(void);
void br_graphics_observe(uint64_t limit,uint64_t used);
