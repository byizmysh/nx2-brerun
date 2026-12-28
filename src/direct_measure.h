// SPDX-License-Identifier: GPL-2.0-only
#pragma once
// Included in the observer. While idle, only test the request flag. There is
// no sample buffer allocation, I/O or system call in a presentation callback.
#define BR_MEASURE_API 1
enum { BR_TEST_MS=30000, BR_MEASURE_BINS=502 };
typedef struct {
    unsigned elapsed, frames, fps10, p95, ram, gpu, samples, drain10;
    uint64_t reads, us, pauses, hits, misses, errors;
} BrMeasure;
typedef struct { BrMeasure before,latest; unsigned left; } BrMeasureView;
static struct {
    BrMeasureView view;
    BrMeasure current;
    BrStream base;
    uint16_t bins[BR_MEASURE_BINS];
    unsigned request, active, paused, epoch, observed;
    unsigned notice, badge, done_ms, has_result;
    bool continuous, invalid_power;
    unsigned charge_first,charge_last,charge_samples;
    uint64_t charge_at,charge_end;
} br_bench;

static inline void br_measure_reset(void) {
    br_bench.view=(BrMeasureView){0};
    br_bench.notice=br_bench.done_ms=0;
    __atomic_store_n(&br_bench.has_result,0,__ATOMIC_RELEASE);
    __atomic_store_n(&br_bench.badge,0,__ATOMIC_RELEASE);
    __atomic_store_n(&br_bench.active,0,__ATOMIC_RELEASE);
    __atomic_store_n(&br_bench.request,0,__ATOMIC_RELEASE);
    __atomic_store_n(&br_bench.paused,0,__ATOMIC_RELEASE);
}
static inline bool br_measure_running(void) {
    unsigned cmd=__atomic_load_n(&br_bench.request,__ATOMIC_ACQUIRE);
    return cmd ? cmd==1 : __atomic_load_n(&br_bench.active,__ATOMIC_ACQUIRE)!=0;
}
static inline void br_measure_request(bool start) {
    __atomic_store_n(&br_bench.request,start?1:2,__ATOMIC_RELEASE);
}
static inline void br_measure_pause(bool menu_open) {
    if (__atomic_exchange_n(&br_bench.paused,(unsigned)menu_open,__ATOMIC_ACQ_REL)!=(unsigned)menu_open)
        __atomic_add_fetch(&br_bench.epoch,1,__ATOMIC_RELAXED);
}
// One optional read from the existing background sampler. MiB remaining,
// not a process-wide high-water mark repurposed as a window measurement.
int br_measure_sampling(void) {
    return __atomic_load_n(&br_bench.active,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&br_bench.paused,__ATOMIC_ACQUIRE);
}
void br_measure_room(unsigned ram, unsigned gpu) {
    if (!br_trace_take()) return;
    BrMeasure *cur=&br_bench.current;
    if (br_measure_sampling() && br_bench.continuous) {
        if (ram && (!cur->ram || cur->ram>ram)) cur->ram=ram;
        if (gpu && (!cur->gpu || cur->gpu>gpu)) cur->gpu=gpu;
        ++cur->samples;
    }
    br_trace_drop();
}
// Raw service units are one thousandth of a percentage point. Reject
// mixed power sources, discontinuities and too-short or quantized samples.
void br_measure_charge(uint64_t now,unsigned raw) {
    if (!br_trace_take()) return;
    if (br_measure_sampling() && br_bench.continuous) {
        if (!raw || raw>100000) br_bench.invalid_power=true;
        else if (!br_bench.charge_samples) {
            br_bench.charge_at=now;
            br_bench.charge_first=raw;
        } else if (now<=br_bench.charge_end || now-br_bench.charge_end>5500 ||
                   raw>br_bench.charge_last) br_bench.invalid_power=true;
        br_bench.charge_end=now;
        br_bench.charge_last=raw;
        ++br_bench.charge_samples;
    }
    br_trace_drop();
}
// Snapshot on demand. The histogram is only scanned for display or on finish.
static inline void br_measure_stats(BrMeasure *cur) {
    if (!cur->frames || !cur->elapsed) return;
    unsigned n=0;
    for (unsigned i=1;i<BR_MEASURE_BINS;++i) {
        n+=br_bench.bins[i];
        if (n*100>=95*cur->frames) { cur->p95=i; break; }
    }
    cur->fps10=(cur->frames*10000+cur->elapsed/2)/cur->elapsed;
    if (!br_bench.invalid_power && br_bench.charge_samples>=8) {
        const uint64_t span=br_bench.charge_end-br_bench.charge_at;
        const unsigned drop=br_bench.charge_first-br_bench.charge_last;
        if (span>=20000 && span<=33000 && drop>=20 && drop<1000) {
            unsigned rate=(unsigned)((drop*36000ull+span/2)/span);
            if (rate<=1000) cur->drain10=rate;
        }
    }
}

// Called with the trace lock held. Keep a short measurement when stopped
// manually, but never replace a valid result with an empty one.
static inline void br_measure_finish(void) {
    BrMeasure *cur=&br_bench.current;
    if (cur->frames) {
        br_measure_stats(cur);
        br_bench.view.before=br_bench.view.latest;
        br_bench.view.latest=*cur;
        __atomic_store_n(&br_bench.has_result,1,__ATOMIC_RELEASE);
        br_bench.notice=2;
    } else br_bench.notice=3;
    br_bench.view.left=0;
    br_bench.done_ms=cur->frames?4000:0;
    __atomic_store_n(&br_bench.badge,cur->frames?31:0,__ATOMIC_RELEASE);
    __atomic_store_n(&br_bench.active,0,__ATOMIC_RELEASE);
}

// Switch 1 stops presenting while the menu is up. Process Finish on
// the menu draw too, so the result is visible before gameplay resumes.
static inline bool br_measure_view(BrMeasureView *out) {
    if (!br_trace_take()) return false;
    unsigned cmd=__atomic_load_n(&br_bench.request,__ATOMIC_ACQUIRE);
    if (cmd==2 && __atomic_compare_exchange_n(&br_bench.request,&cmd,0,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)
            && __atomic_load_n(&br_bench.active,__ATOMIC_ACQUIRE)) br_measure_finish();
    *out=br_bench.view;
    if (cmd==1) { out->left=30; out->before=out->latest; out->latest=(BrMeasure){0}; }
    else if (out->left) {
        out->before=out->latest;
        out->latest=br_bench.current;
        br_measure_stats(&out->latest);
    }
    br_trace_drop();
    return true;
}

static inline bool br_measure_ready(void) {
    return __atomic_load_n(&br_bench.has_result,__ATOMIC_ACQUIRE)!=0;
}
// Seconds remaining, 31 for the short completion banner, 0 when hidden.
static inline unsigned br_measure_badge(void) {
    return __atomic_load_n(&br_bench.badge,__ATOMIC_ACQUIRE);
}

// Caller holds the timeline lock. Snapshot deltas exclude time in BreRun
// menus and the first pair of samples spanning sleep or loss of presents.
static inline void br_measure_step(uint64_t dt) {
    unsigned cmd=__atomic_load_n(&br_bench.request,__ATOMIC_ACQUIRE);
    if (cmd) {
        cmd=__atomic_exchange_n(&br_bench.request,0,__ATOMIC_ACQ_REL);
        if (cmd==2) {
            if (__atomic_load_n(&br_bench.active,__ATOMIC_RELAXED)) br_measure_finish();
            return;
        }
        __atomic_store_n(&br_bench.active,1,__ATOMIC_RELEASE);
        br_bench.notice=1;
        br_bench.done_ms=0;
        __atomic_store_n(&br_bench.badge,30,__ATOMIC_RELEASE);
        br_bench.continuous=false;
        br_bench.current=(BrMeasure){0};
        br_bench.charge_samples=0;
        br_bench.invalid_power=false;
        br_bench.view.left=30;
        memset(br_bench.bins,0,sizeof br_bench.bins);
    }
    if (!__atomic_load_n(&br_bench.active,__ATOMIC_RELAXED)) {
        if (br_bench.done_ms) {
            br_bench.done_ms=dt>=br_bench.done_ms?0:br_bench.done_ms-(unsigned)dt;
            if (!br_bench.done_ms) __atomic_store_n(&br_bench.badge,0,__ATOMIC_RELEASE);
        }
        return;
    }
    const unsigned epoch=__atomic_load_n(&br_bench.epoch,__ATOMIC_ACQUIRE);
    if (epoch!=br_bench.observed || dt>3000) {
        if (br_bench.charge_samples) br_bench.invalid_power=true;
        br_bench.continuous=false;
    }
    br_bench.observed=epoch;
    if (__atomic_load_n(&br_bench.paused,__ATOMIC_ACQUIRE)) {
        br_bench.continuous=false;
        return;
    }
    BrMeasure *cur=&br_bench.current;
    if (!br_bench.continuous) {
        if (br_stream_take()) {
            br_bench.base=br_stream;
            br_stream_drop();
            br_bench.continuous=true;
        }
        return;
    }
    if (!dt) return;
    unsigned bin=dt>=BR_MEASURE_BINS ? BR_MEASURE_BINS-1 : (unsigned)dt;
    ++br_bench.bins[bin];
    ++cur->frames;
    cur->elapsed+=(unsigned)dt;
    if (br_stream_take()) {
        BrStream io=br_stream;
        br_stream_drop();
        cur->reads+=io.reads-br_bench.base.reads;
        cur->us+=io.us-br_bench.base.us;
        cur->pauses+=io.pauses-br_bench.base.pauses;
        cur->hits+=io.hits-br_bench.base.hits;
        cur->misses+=io.misses-br_bench.base.misses;
        cur->errors+=io.errors-br_bench.base.errors;
        br_bench.base=io;
    }
    unsigned left=cur->elapsed<BR_TEST_MS ? (BR_TEST_MS-cur->elapsed+999)/1000 : 0;
    if (left!=br_bench.view.left) {
        br_bench.view.left=left;
        if (left) __atomic_store_n(&br_bench.badge,left,__ATOMIC_RELEASE);
        else br_measure_finish();
    }
}

// Presentation can run on a game SDK thread with no newlib TLS. Even
// integer-only snprintf aborts there. Write into the caller's buffer only.
typedef struct { char *dst; size_t left; } BrMeasureText;
static inline void br_mtext(BrMeasureText *t,const char *s) {
    if (!t->left) return;
    while (*s && t->left>1) { *t->dst++=*s++; --t->left; }
    *t->dst=0;
}
static inline void br_mnum(BrMeasureText *t,uint64_t n) {
    char digits[21];
    char *s=digits+sizeof digits-1;
    *s=0;
    do { *--s=(char)('0'+n%10); n/=10; } while (n);
    br_mtext(t,s);
}
static inline void br_measure_tip(const BrMeasureView *v,int classic,char tip[96]) {
    const BrMeasure *a=&v->before,*b=&v->latest;
    BrMeasureText t={tip,96};
    if (v->left) {
        br_mnum(&t,v->left);
        br_mtext(&t,classic?" s left. Close menu to resume.":" s left. Measuring live frames.");
    } else if (!b->frames) br_mtext(&t,"Use the same scene for both tests.");
    else if (b->frames<120) {
        br_mtext(&t,"Only "); br_mnum(&t,b->frames); br_mtext(&t," frames. Keep settings.");
    } else if (b->errors) {
        br_mnum(&t,b->errors); br_mtext(&t," read errors. Check storage.");
    } else if (b->pauses>=2) {
        br_mnum(&t,b->pauses); br_mtext(&t," reads >=50 ms. Retry this scene.");
    } else if (b->gpu && b->gpu<=5 && a->frames>=120 && b->p95>a->p95+2) {
        br_mnum(&t,b->gpu-1); br_mtext(&t," MiB GPU free. ");
        br_mtext(&t,classic?"Try lower 3D resolution.":"Try another host.");
    } else if (a->frames>=120 && !a->errors) {
        int64_t change=(int64_t)b->p95-a->p95;
        br_mtext(&t,change>0?"P95 +":change<0?"P95 -":"P95 ");
        br_mnum(&t,change<0?-change:change);
        br_mtext(&t,change>2?" ms. Check the same scene.":" ms. Keep settings.");
    } else {
        br_mtext(&t,"P95 "); br_mnum(&t,b->p95); br_mtext(&t," ms. Repeat the same scene.");
    }
}
