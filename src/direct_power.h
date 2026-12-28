// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "direct_performance.h"

enum { BR_SOURCE_UNKNOWN, BR_SOURCE_HANDHELD, BR_SOURCE_DOCKED, BR_SOURCE_CHARGING };
typedef struct {
    BrPerformance saved, launch;
    bool classic;
    unsigned source, candidate;
    uint64_t since;
} BrPowerState;

// Only sample PSM at launch and in the log worker. Docked mode wins over
// cable power and missing PSM data uses the regular handheld settings.
static inline unsigned br_power_source(BrPerformance saved,bool classic,unsigned display) {
#ifdef __SWITCH2__
    if (br_charge_options(saved,classic,display) && R_SUCCEEDED(psmInitialize())) {
        PsmChargerType charger=PsmChargerType_Unconnected;
        const Result rc=psmGetChargerType(&charger);
        psmExit();
        if (R_SUCCEEDED(rc) && (charger==PsmChargerType_EnoughPower || charger==PsmChargerType_LowPower))
            return BR_SOURCE_CHARGING;
    }
#else
    (void)saved; (void)classic;
#endif
    return display<=2 ? display : BR_SOURCE_UNKNOWN;
}
static inline unsigned br_power_display(const BrPowerState *state) {
    return state->source==BR_SOURCE_CHARGING ? BR_SOURCE_HANDHELD : state->source;
}
static inline BrPerformance br_power_profile(const BrPowerState *state) {
    return state->source==BR_SOURCE_CHARGING ? br_charge_profile(state->saved,state->classic,1) :
        br_launch_profile(state->saved,state->classic,state->source);
}
static inline BrPerformance br_power_begin(BrPowerState *state,BrPerformance saved,bool classic,unsigned display) {
    *state=(BrPowerState){.saved=saved,.classic=classic,.source=br_power_source(saved,classic,display)};
    state->launch=br_power_profile(state);
    return state->launch;
}
static inline unsigned br_power_cap(const BrPowerState *state) {
    unsigned display=br_power_display(state);
    return display ? br_display_fps(br_power_profile(state),display-1) : 0;
}
static inline bool br_power_update(BrPowerState *state,unsigned display,uint64_t ms) {
    unsigned next=br_power_source(state->saved,state->classic,display);
    if (!next || next==state->source) {
        state->candidate=0;
        return false;
    }
    // Two consecutive samples. Never count time spent suspended as proof.
    if (state->candidate!=next || ms<state->since || ms-state->since>6000) {
        state->candidate=next;
        state->since=ms;
        return false;
    }
    if (ms-state->since<2000) return false;
    state->source=next;
    state->candidate=0;
    return true;
}
static inline void br_power_report(const BrPowerState *state,BrRun *r) {
    BrPerformance target=br_power_profile(state);
    r->display=br_power_display(state);
    br_run_request(r,target);
    r->power=state->source==BR_SOURCE_CHARGING ? BR_RUN_CHARGING : 0;
    // Presets also control startup-only pacing, buffers and graphics. Live
    // limits are the only fields handed to the renderer after startup.
    BrPerformance initial=br_launch_effective(state->launch,state->classic);
    BrPerformance wanted=br_launch_effective(target,state->classic);
    if (memcmp(initial.value,wanted.value,BR_PROFILE)) r->power|=BR_RUN_RESTART;
}
