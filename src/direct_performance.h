// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// The first two controls are also available on Switch 2. Zero delegates
// each decision to the game or its existing runtime defaults.
enum { BR_PACING, BR_BOOST, BR_MODE, BR_VRR, BR_POWER, BR_FSR, BR_CORES, BR_COMPAT, BR_REFRESH, BR_RENDER, BR_FORCE_FPS, BR_TUNING_COUNT };
typedef struct { uint8_t value[BR_TUNING_COUNT]; } BrPerformance;

static inline unsigned br_choices(unsigned row, bool classic) {
    static const unsigned choices[] = {6,2,3,3,2,3,2,5,3,9,4};
    return row>=BR_TUNING_COUNT ? 0 : row==BR_PACING && !classic ? 2 : choices[row];
}
static inline bool br_valid_performance(BrPerformance p) {
    for (unsigned i=0;i<BR_TUNING_COUNT;++i)
        if (p.value[i]>=br_choices(i,true)) return false;
    return true;
}
static inline bool br_decode_performance(const char *text, BrPerformance *result) {
    const size_t n=strlen(text);
    if (n<8 || n>BR_TUNING_COUNT) return false;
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
    if (!br_valid_performance(candidate)) return false;
    *result=candidate;
    return true;
}
static inline bool br_performance_changed(BrPerformance a, BrPerformance b) {
    return memcmp(a.value,b.value,BR_TUNING_COUNT)!=0;
}
static const char *const br_tuning_keys[]={"framerate","boost","mode","vrr","handheldboost","fsr","cores","compat_memory","refresh","resolution","forcefps"};
static inline const char *br_engine_preference(BrPerformance p, const char *name) {
    static const char *const values[][9]={
        {"","unlocked","30","40","60","120"},{"","always"},{"","handheld","docked"},{"","on","off"},
        {"","on"},{"none","on","sharper"},{"","wide"},{"","1024","2048","3072","3584"},{"","60","120"},{"","360","480","540","720","900","1080","1440","2160"},{"","60","90","120"}
    };
    for (unsigned i=0;i<BR_TUNING_COUNT;++i)
        if (!strcmp(br_tuning_keys[i],name)) return values[i][p.value[i]<br_choices(i,true) ? p.value[i] : 0];
    return NULL;
}
static inline bool br_needs_overlay(BrPerformance p) {
    return p.value[BR_FORCE_FPS] || p.value[BR_RENDER] || p.value[BR_PACING] || p.value[BR_REFRESH] || p.value[BR_VRR] || p.value[BR_FSR];
}

// Keep the stored field order stable while grouping the two display controls.
static inline unsigned br_tuning_row(unsigned cursor, bool classic) {
    if (!classic || cursor==0 || cursor>BR_REFRESH) return cursor;
    return cursor==1 ? (unsigned)BR_REFRESH : cursor-1;
}

// Force FPS is opt-in in the in-game Experimental submenu only.
static inline unsigned br_tuning_rows(bool classic) { return classic ? BR_FORCE_FPS : 2; }
