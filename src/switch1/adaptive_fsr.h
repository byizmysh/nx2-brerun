// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Render thread state. Consume delayed GPU timestamps, never CPU presentation
// time (which includes pacing and display waits). Missing samples fail closed.
typedef struct {
    unsigned target, cheap, costly, missed, hold, retries, stable, load;
    int on;
} BrFsrBudget;

static inline int br_fsr_frame(BrFsrBudget *s,unsigned target,uint64_t busy_ns) {
    if (target<15 || target>120) {
        *s=(BrFsrBudget){0};
        return 0;
    }
    if (target!=s->target) *s=(BrFsrBudget){.target=target};
    if (!busy_ns || busy_ns>=100000000) {
        if (++s->missed>=8) *s=(BrFsrBudget){0};
        return s->on;
    }
    s->missed=0;
    const uint64_t load=busy_ns*target; // 1,000,000,000 at full frame budget
    // Smoothed share of the target interval, not GPU utilization.
    unsigned percent=(unsigned)((load+5000000)/10000000);
    s->load=s->load ? (s->load*7+percent+4)/8 : percent;
    if (s->hold) { --s->hold; return 0; }
    if (s->on) {
        if (load>1000000000) ++s->costly;
        else if (s->costly) --s->costly;
        if (s->costly>=12) {
            // Repeated load swings get progressively longer recovery windows.
            unsigned retries=s->retries<3 ? s->retries+1 : 3;
            *s=(BrFsrBudget){.target=target,.hold=target*(3u<<(retries-1)),
                             .retries=retries,.load=s->load};
        } else if (!s->costly && ++s->stable>=target*10) {
            s->stable=s->retries=0;
        } else if (s->costly) s->stable=0;
    } else if (!s->hold) {
        if (load<700000000) ++s->cheap;
        else s->cheap=0;
        if (s->cheap>=target) *s=(BrFsrBudget){.target=target,.on=1,.retries=s->retries,.load=s->load};
    }
    return s->on;
}

enum { BR_FILTER_NONE,BR_FILTER_NO_TIMER,BR_FILTER_HOLD,BR_FILTER_WAIT,
       BR_FILTER_NATIVE,BR_FILTER_ACTIVE,BR_FILTER_UNAVAILABLE,BR_FILTER_SHARP };
static inline unsigned br_filter_status(const BrFsrBudget *s,int mode,int ready,int active,int up) {
    if (!mode) return BR_FILTER_NONE;
    if (!ready) return BR_FILTER_UNAVAILABLE;
    if (active) return up ? BR_FILTER_ACTIVE : BR_FILTER_SHARP;
    if (mode!=3 || s->on) return BR_FILTER_UNAVAILABLE;
    if (!s->target || s->missed) return BR_FILTER_NO_TIMER;
    if (s->hold) return BR_FILTER_HOLD;
    return s->cheap ? BR_FILTER_WAIT : BR_FILTER_NATIVE;
}
