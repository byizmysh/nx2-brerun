// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// The first two controls are also available on Switch 2. Zero delegates
// each decision to the game or its existing runtime defaults.
enum { BR_PACING, BR_BOOST, BR_MODE, BR_VRR, BR_POWER, BR_FSR, BR_CORES, BR_COMPAT, BR_REFRESH, BR_RENDER, BR_FORCE_FPS, BR_PROFILE, BR_PORTABLE_CAP, BR_TV_CAP, BR_PORTABLE_PRESET, BR_TV_PRESET, BR_CHARGE_CAP, BR_CHARGE_RENDER, BR_TUNING_COUNT };
enum { BR_AUTO, BR_STABLE, BR_FAST, BR_CUSTOM };
typedef struct { uint8_t value[BR_TUNING_COUNT]; } BrPerformance;

static inline unsigned br_choices(unsigned row, bool classic) {
    static const unsigned choices[] = {6,2,3,3,2,4,2,5,3,9,4,4,5,5,7,7,5,10};
    if (!classic && row==BR_CHARGE_RENDER) return 1;
    if (!classic && (row==BR_PORTABLE_PRESET || row==BR_TV_PRESET)) return 4;
    return row>=BR_TUNING_COUNT ? 0 : row==BR_PACING && !classic ? 2 : choices[row];
}
static inline bool br_valid_performance(BrPerformance p) {
    for (unsigned i=0;i<BR_TUNING_COUNT;++i)
        if (p.value[i]>=br_choices(i,true)) return false;
    return true;
}
static inline bool br_decode_performance(const char *text, BrPerformance *result) {
    const size_t n=strlen(text);
    if (n<8 || n>BR_TUNING_COUNT || n==BR_TV_CAP || n==BR_TV_PRESET || n==BR_CHARGE_RENDER) return false;
    BrPerformance candidate={0};
    for (unsigned i=0;i<n;++i) candidate.value[i]=(uint8_t)(text[i]-'0');
    // The old third option requested 120 Hz and unlocked presentation.
    if (n==8) {
        if (candidate.value[BR_PACING]>2) return false;
        if (candidate.value[BR_PACING]==2) {
            candidate.value[BR_PACING]=1;
            candidate.value[BR_REFRESH]=2;
        }
    }
    if (n<=BR_PROFILE) {
        for (unsigned i=0;i<n;++i)
            if (candidate.value[i]) candidate.value[BR_PROFILE]=BR_CUSTOM;
    }
    if (!br_valid_performance(candidate)) return false;
    *result=candidate;
    return true;
}
// Keep the legacy 16-digit record and report signature when charging options are off.
static inline unsigned br_tuning_digits(BrPerformance p) {
    return p.value[BR_CHARGE_CAP] || p.value[BR_CHARGE_RENDER] ? BR_TUNING_COUNT : BR_CHARGE_CAP;
}
static inline bool br_performance_changed(BrPerformance a, BrPerformance b) {
    return memcmp(a.value,b.value,BR_TUNING_COUNT)!=0;
}
static const char *const br_tuning_keys[]={"framerate","boost","mode","vrr","handheldboost","fsr","cores","compat_memory","refresh","resolution","forcefps"};
static inline const char *br_engine_preference(BrPerformance p, const char *name) {
    static const char *const values[][9]={
        {"","unlocked","30","40","60","120"},{"","always"},{"","handheld","docked"},{"","on","off"},
        {"","on"},{"none","on","sharper","adaptive"},{"","wide"},{"","1024","2048","3072","3584"},{"","60","120"},{"","360","480","540","720","900","1080","1440","2160"},{"","60","90","120"}
    };
    for (unsigned i=0;i<BR_PROFILE;++i)
        if (!strcmp(br_tuning_keys[i],name)) return values[i][p.value[i]<br_choices(i,true) ? p.value[i] : 0];
    return NULL;
}
static inline bool br_needs_overlay(BrPerformance p) {
    return p.value[BR_PORTABLE_CAP] || p.value[BR_TV_CAP] || p.value[BR_FORCE_FPS] || p.value[BR_RENDER] || p.value[BR_PACING] || p.value[BR_REFRESH] || p.value[BR_VRR] || p.value[BR_FSR];
}

// Keep the stored field order stable while grouping the two display controls.
static inline unsigned br_tuning_row(unsigned cursor, bool classic) {
    const unsigned base=classic ? BR_FORCE_FPS : 2;
    if (cursor>=base) return BR_PORTABLE_CAP+(cursor-base);
    if (!classic || cursor==0 || cursor>BR_REFRESH) return cursor;
    return cursor==1 ? (unsigned)BR_REFRESH : cursor-1;
}

// Force FPS is opt-in in the in-game Experimental submenu only.
static inline unsigned br_tuning_rows(bool classic) { return classic ? BR_FORCE_FPS+6 : 2+5; }

// A preset can hide manual choices, including explicit clocks and forced FPS.
// In-game edits must not erase or silently reactivate those dormant settings.
static inline bool br_custom_parked(BrPerformance saved) {
    if (saved.value[BR_PROFILE]==BR_CUSTOM) return false;
    saved.value[BR_PROFILE]=BR_AUTO;
    return br_performance_changed(saved,(BrPerformance){0});
}

// Presets do not overwrite the user's last Custom values.
static inline unsigned br_profile_rows(BrPerformance p,bool classic) {
    return 1 + (p.value[BR_PROFILE]==BR_CUSTOM ? br_tuning_rows(classic) : 0);
}
static inline unsigned br_next_profile(unsigned profile,bool back,bool native) {
    const unsigned step=back ? 3 : 1;
    unsigned next=(profile+step)%4;
    return native && next==BR_STABLE ? (next+step)%4 : next;
}
static inline BrPerformance br_effective_performance(BrPerformance saved,bool classic) {
    if (saved.value[BR_PROFILE]==BR_CUSTOM) return saved;
    BrPerformance p={0};
    if (saved.value[BR_PROFILE]==BR_STABLE) p.value[BR_PACING]=2;
    if (saved.value[BR_PROFILE]==BR_FAST) {
        if (classic) p.value[BR_RENDER]=4; // 720p request on supported titles
        else p.value[BR_BOOST]=1;          // module loading only
    }
    return p;
}

// Match the physical display once, before graphics heaps are allocated.
// Keep the two live caps independent of startup-only changes to render targets.
static inline BrPerformance br_launch_profile(BrPerformance saved,bool classic,unsigned display) {
    if (saved.value[BR_PROFILE]!=BR_CUSTOM) {
        BrPerformance clean={0};
        clean.value[BR_PROFILE]=saved.value[BR_PROFILE];
        return clean;
    }
    if (display<1 || display>2) return saved;
    const unsigned row=display==1 ? BR_PORTABLE_PRESET : BR_TV_PRESET;
    unsigned preset=saved.value[row];
    if (!preset || preset>=br_choices(row,classic)) return saved;
    BrPerformance next={0};
    next.value[BR_PROFILE]=preset<=3 ? preset-1 : (unsigned)BR_CUSTOM;
    if (preset>=4) next.value[BR_RENDER]=preset==4 ? 3 : preset-1;
    next.value[BR_PORTABLE_CAP]=saved.value[BR_PORTABLE_CAP];
    next.value[BR_TV_CAP]=saved.value[BR_TV_CAP];
    return next;
}
static inline BrPerformance br_launch_effective(BrPerformance launch,bool classic) {
    BrPerformance result=br_effective_performance(launch,classic);
    result.value[BR_PORTABLE_CAP]=launch.value[BR_PORTABLE_CAP];
    result.value[BR_TV_CAP]=launch.value[BR_TV_CAP];
    return result;
}

// Apply only the two explicit overrides on top of the normal handheld launch.
static inline bool br_charge_options(BrPerformance saved,bool classic,unsigned display) {
    return display==1 && saved.value[BR_PROFILE]==BR_CUSTOM &&
        (saved.value[BR_CHARGE_CAP] || (classic && saved.value[BR_CHARGE_RENDER]));
}
static inline BrPerformance br_charge_profile(BrPerformance saved,bool classic,unsigned display) {
    BrPerformance launch=br_launch_profile(saved,classic,display);
    if (!br_charge_options(saved,classic,display)) return launch;
    unsigned render=saved.value[BR_CHARGE_RENDER], cap=saved.value[BR_CHARGE_CAP];
    if (classic && render && render<br_choices(BR_CHARGE_RENDER,true)) {
        // Expand a handheld preset before replacing its resolution. Its pacing
        // stays active and dormant Custom choices stay parked.
        launch=br_launch_effective(launch,true);
        launch.value[BR_PROFILE]=BR_CUSTOM;
        launch.value[BR_RENDER]=render-1;
    }
    if (cap && cap<br_choices(BR_CHARGE_CAP,classic)) launch.value[BR_PORTABLE_CAP]=cap;
    return launch;
}

static inline unsigned br_display_fps(BrPerformance p,unsigned mode) {
    static const unsigned hz[]={0,30,40,60,120};
    if (mode>1) return 0;
    const unsigned choice=p.value[mode ? BR_TV_CAP : BR_PORTABLE_CAP];
    return choice<5 ? hz[choice] : 0;
}

#include "direct_session_report.h"
static inline unsigned br_profile_stamp(BrPerformance launch) {
    unsigned hash=2166136261u;
    for(unsigned i=0;i<br_tuning_digits(launch);i++) hash=(hash^launch.value[i])*16777619u;
    return hash;
}
static inline void br_run_request(BrRun *r,BrPerformance saved) {
    BrPerformance p=br_launch_effective(saved,r->classic);
    r->profile=saved.value[BR_PROFILE];
    r->settings=br_profile_stamp(saved);
    r->requested=r->display ? br_display_fps(p,r->display-1) : 0;
    static const unsigned rates[]={0,0,30,40,60,120};
    if (!r->requested && p.value[BR_PACING]<6) r->requested=rates[p.value[BR_PACING]];
    static const unsigned heights[]={0,360,480,540,720,900,1080,1440,2160};
    if (r->classic && p.value[BR_RENDER]<9) r->render=heights[p.value[BR_RENDER]];
}

// Suggestions are display-only until the user explicitly stages one.
// Never guess a GPU fault from frame time or memory occupancy.
enum { BR_ADVICE_NONE,BR_ADVICE_FAULT,BR_ADVICE_HOST,BR_ADVICE_PROFILE,
       BR_ADVICE_LOW,BR_ADVICE_LIMIT,BR_ADVICE_MEMORY,BR_ADVICE_STABLE,BR_ADVICE_KEEP,
       BR_ADVICE_VERSION,BR_ADVICE_RATE,BR_ADVICE_40,BR_ADVICE_READ,BR_ADVICE_RESTART };
static inline unsigned br_rate_advice(const BrRun *r,uint64_t revision,unsigned fallback,bool limiter) {
    if (r->read_errors) return BR_ADVICE_READ;
    if (!revision || revision!=r->revision) return BR_ADVICE_VERSION;
    if (!limiter || !r->hz || r->vrr || !r->display) return fallback;
    if (r->requested && (r->requested>r->hz || (r->requested==40 && r->hz%40!=0)))
        return BR_ADVICE_RATE;
    unsigned p95 = r->timing & 65535;
    if (r->hz==120 && r->classic && p95>=19 && p95<=25 && r->requested!=40 &&
        r->requested!=30 && r->active!=31 && r->active!=41 && fallback==BR_ADVICE_KEEP)
        return BR_ADVICE_40;
    return fallback;
}
static inline unsigned br_advice(const BrRun *r,uint64_t host,BrPerformance current,bool limiter) {
    if (!r->serial) return BR_ADVICE_NONE;
    if (r->state==BR_RUN_FAULT) return BR_ADVICE_FAULT;
    // A failed or short RomFS read can stall presentation independently
    // of GPU load. Do not suggest overriding the FPS cap for this sample.
    if (r->read_errors) return BR_ADVICE_READ;
    if (!host || host!=r->host) return BR_ADVICE_HOST;
    BrPerformance launch=br_launch_profile(current,r->classic,r->display);
    if (launch.value[BR_PROFILE]!=r->profile || br_profile_stamp(launch)!=r->settings) {
        // Compare against the launch snapshot even if the cable has since moved.
        launch=br_charge_profile(current,r->classic,r->display);
        if (launch.value[BR_PROFILE]!=r->profile || br_profile_stamp(launch)!=r->settings) return BR_ADVICE_PROFILE;
    }
    if (r->power&BR_RUN_RESTART) return BR_ADVICE_RESTART;
    if (r->seconds<12 || r->samples<180 || !(r->timing&65535)) return BR_ADVICE_LOW;
    if (r->limit_kib && r->peak_kib*100ull>=r->limit_kib*95ull) return BR_ADVICE_MEMORY;
    unsigned slow=r->timing>>16;
    if (r->profile!=BR_STABLE && r->active!=31 && r->requested!=30 &&
        (r->timing&65535)>=40 && slow>=6 && slow*100>=r->samples*3)
        return limiter ? BR_ADVICE_STABLE : BR_ADVICE_LIMIT;
    return BR_ADVICE_KEEP;
}
