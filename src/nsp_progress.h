// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Each new byte is written and verified once. Already present files are
// excluded from required. Keep independent clocks for I/O in each direction.
typedef struct {
    uint64_t bytes[2], ns[2], last_pos, last_ns, publish_ns;
    unsigned phase;
} BrNspClock;

typedef struct {
    unsigned percent, step, steps;
    double mib_s;
    uint64_t eta, stamp_ns;
    bool finishing;
} BrNspSample;

static inline bool br_nsp_sample(BrNspClock *c, BrNspSample *out, uint64_t required, bool both,
                                 const char *stage, uint64_t pos, uint64_t total, uint64_t now) {
    if (!required || !total || pos>total || now<c->last_ns) return false;
    bool finishing = !strcmp(stage,"Finishing NSP");
    unsigned read = !strncmp(stage,"Checking ",9);
    unsigned phase = finishing ? c->phase : (both && strstr(stage,"game") ? 3u : 1u) + read;
    if (!phase || phase<c->phase) return false;
    bool changed=phase!=c->phase;
    if (changed) {
        c->last_pos=0;
        c->last_ns=now;
        c->phase=phase;
    }
    if (!finishing) {
        if (pos<c->last_pos || pos-c->last_pos>required-c->bytes[read]) return false;
        c->bytes[read]+=pos-c->last_pos;
        c->ns[read]+=now-c->last_ns;
        c->last_pos=pos;
    }
    c->last_ns=now;
    if (!changed && pos<total && now-c->publish_ns<250000000) return false;
    c->publish_ns=now;
    *out=(BrNspSample){.stamp_ns=now,.step=phase,.steps=both ? 4 : 2,.finishing=finishing};
    double fraction=0.5*((double)c->bytes[0]/required+(double)c->bytes[1]/required);
    out->percent=fraction>=0.99 ? 99 : (unsigned)(100*fraction);
    if (finishing || c->ns[read]<250000000 || !c->bytes[read]) return true;
    double rate=(double)c->bytes[read]*1e9/c->ns[read];
    out->mib_s=rate/1048576.0;
    double left=0;
    for (unsigned i=0;i<2;++i) {
        double r=c->ns[i]>=250000000 && c->bytes[i] ? (double)c->bytes[i]*1e9/c->ns[i] : rate;
        left+=(required-c->bytes[i])/r;
    }
    out->eta=left>=359999 ? 359999 : (uint64_t)(left+0.999);
    return true;
}

static inline void br_nsp_time(char text[24], uint64_t seconds) {
    snprintf(text,24,"%02llu:%02u:%02u",(unsigned long long)(seconds/3600),
             (unsigned)(seconds/60%60),(unsigned)(seconds%60));
}
