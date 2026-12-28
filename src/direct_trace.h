// SPDX-License-Identifier: GPL-2.0-only
// Included by both Direct observers. On the game threads use only the existing
// clock sample, fixed storage and try-locks. Never wait for the log writer.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "direct_io_metrics.h"
enum { BR_TRACE_EVENTS=16, BR_TRACE_SAMPLES=1536, BR_TRACE_TAIL=256 };
typedef struct { uint32_t at, value; const char *event; } BrTraceEvent;
typedef struct {
    BrTraceEvent events[BR_TRACE_EVENTS];
    unsigned head, count, entered, returned, size, failed;
    uint64_t start, last;
} BrTraceLog;

static struct {
    BrTraceLog log;
    unsigned lock, metrics;
    bool detail, armed, requested, stalled, error_reported, ended;
    uint64_t next;
    unsigned first, count;
    uint32_t at[BR_TRACE_SAMPLES];
    uint16_t duration[BR_TRACE_SAMPLES], hist[BR_TRACE_TAIL+1];
} br_timeline;

// Present calls alone are insufficient. Charge only adjacent returns,
// excluding the first frame and any loading or suspend gap over one second.
static uint64_t br_presented_ms, br_last_return_ms;
uint64_t br_activity_frames(void) {
    return __atomic_load_n(&br_presented_ms,__ATOMIC_RELAXED);
}
static unsigned br_refresh;
static uint64_t br_handoff_time;
uint64_t br_run_handoff_time(void) {
    return __atomic_load_n(&br_handoff_time,__ATOMIC_ACQUIRE);
}
static unsigned br_run_limit,br_run_filter,br_trace_generation;
// Writer and observer live in different translation units in the runtime.
unsigned br_run_generation(void) {
    return __atomic_load_n(&br_trace_generation,__ATOMIC_ACQUIRE);
}
static inline bool br_trace_take(void) {
    return !__atomic_exchange_n(&br_timeline.lock,1,__ATOMIC_ACQUIRE);
}
static inline void br_trace_drop(void) {
    __atomic_store_n(&br_timeline.lock,0,__ATOMIC_RELEASE);
}
#include "direct_measure.h"
static void br_trace_event(uint64_t ms,const char *name,unsigned value) {
    BrTraceLog *log=&br_timeline.log;
    log->events[log->head]=(BrTraceEvent){ms>=log->start ? (uint32_t)(ms-log->start) : 0,value,name};
    log->head=(log->head+1)%BR_TRACE_EVENTS;
    if (log->count<BR_TRACE_EVENTS) ++log->count;
}

// Called from main at display handoff. No observation before this point is
// attributed to the game. Reset even when returning from an earlier load.
void br_trace_begin(uint64_t ms,int detailed) {
    if (!br_trace_take()) return;
    if (br_stream_take()) { br_stream=(BrStream){0}; br_stream_drop(); }
    __atomic_store_n(&br_refresh,0,__ATOMIC_RELAXED);
    br_measure_reset();
    br_timeline.log=(BrTraceLog){.start=ms};
    br_last_return_ms=0;
    __atomic_store_n(&br_presented_ms,0,__ATOMIC_RELAXED);
    br_timeline.detail=detailed;
    br_timeline.requested=br_timeline.stalled=br_timeline.error_reported=br_timeline.ended=false;
    br_timeline.next=0;
    br_timeline.first=br_timeline.count=0;
    __atomic_store_n(&br_run_limit,0,__ATOMIC_RELAXED);
    __atomic_store_n(&br_run_filter,0,__ATOMIC_RELAXED);
    __atomic_store_n(&br_timeline.metrics,0,__ATOMIC_RELAXED);
    br_timeline.armed=true;
    br_trace_event(ms,"handoff",0);
    unsigned generation=br_run_generation()+1;
    __atomic_store_n(&br_handoff_time,ms,__ATOMIC_RELEASE);
    __atomic_store_n(&br_trace_generation,generation ? generation : 1,__ATOMIC_RELEASE);
    br_trace_drop();
}

static inline void br_trace_note(uint64_t ms,const char *event,unsigned value,bool failed) {
    if (!br_trace_take()) return;
    if (br_timeline.armed) {
        br_trace_event(ms,event,value);
        if (failed) ++br_timeline.log.failed;
    }
    br_trace_drop();
}

static inline void br_trace_size(unsigned w,unsigned h) {
    if (!br_trace_take()) return;
    unsigned size=(w<<16)|(h&65535);
    if (br_timeline.armed && size!=br_timeline.log.size) {
        br_timeline.log.size=size;
        br_trace_event(br_timeline.log.last ? br_timeline.log.last : br_timeline.log.start,"surface",size);
    }
    br_trace_drop();
}

static inline void br_trace_return(void) {
    if (!br_trace_take()) return;
    if (br_timeline.armed) {
        ++br_timeline.log.returned;
        uint64_t now=br_timeline.log.last;
        if (br_last_return_ms && now>br_last_return_ms && now-br_last_return_ms<=1000)
            __atomic_store_n(&br_presented_ms,br_activity_frames()+now-br_last_return_ms,__ATOMIC_RELAXED);
        br_last_return_ms=now;
    }
    br_trace_drop();
}

static inline void br_trace_present(uint64_t ms) {
    if (!br_trace_take()) return;
    BrTraceLog *log=&br_timeline.log;
    if (!br_timeline.armed || ms<log->start || ms<log->last) { br_trace_drop(); return; }
    uint64_t delta=ms-log->last;
    br_measure_step(delta);
    log->last=ms;
    ++log->entered;
    if (log->entered==1) br_trace_event(ms,"first-present",1);
    else if (delta>=250) br_trace_event(ms,"gap-ms",(unsigned)delta);
    else if (log->entered==60) br_trace_event(ms,"present",60);

    // Ignore suspended sessions. Count gaps over twice the median of the
    // current cadence, so a steady 30 FPS game is not penalised for missing 60.
    if (log->entered==1 || delta>3000) {
        br_timeline.first=br_timeline.count=0;
        for (unsigned i=0;i<=BR_TRACE_TAIL;i++) br_timeline.hist[i]=0;
        __atomic_store_n(&br_timeline.metrics,0,__ATOMIC_RELAXED);
        br_timeline.next=ms+500;
    } else if (delta) {
        while (br_timeline.count && (br_timeline.count==BR_TRACE_SAMPLES ||
               (uint32_t)ms-br_timeline.at[br_timeline.first]>=10000)) {
            --br_timeline.hist[br_timeline.duration[br_timeline.first]];
            br_timeline.first=(br_timeline.first+1)%BR_TRACE_SAMPLES;
            --br_timeline.count;
        }
        unsigned pos=(br_timeline.first+br_timeline.count++)%BR_TRACE_SAMPLES;
        unsigned bin=delta>BR_TRACE_TAIL?BR_TRACE_TAIL:(unsigned)delta;
        br_timeline.at[pos]=(uint32_t)ms;
        br_timeline.duration[pos]=bin;
        ++br_timeline.hist[bin];
        if (ms>=br_timeline.next) {
            unsigned below=0,median=0,p95=0,slow=0;
            for(unsigned i=1;i<=BR_TRACE_TAIL;i++) {
                below+=br_timeline.hist[i];
                if (!median && below*2>=br_timeline.count) median=i;
                if (!p95 && below*100>=br_timeline.count*95) p95=i;
                if (median && i>2*median) slow+=br_timeline.hist[i];
            }
            __atomic_store_n(&br_timeline.metrics,(slow<<16)|p95,__ATOMIC_RELAXED);
            br_timeline.next=ms+500;
        }
    }
    br_trace_drop();
}

static inline unsigned br_trace_metrics(void) {
    return __atomic_load_n(&br_timeline.metrics,__ATOMIC_RELAXED);
}

// Only the loader's existing writer formats text. One opt-in checkpoint,
// one idle warning, one initialisation failure and one final sample at most.
size_t br_trace_sample(char *out,size_t cap,uint64_t ms,int last,int fatal) {
    if (!br_run_generation() || !br_trace_take()) return 0;
    BrTraceLog *s=&br_timeline.log;
    if (!br_timeline.armed || br_timeline.ended || ms<s->start || ms<s->last) {
        br_trace_drop(); return 0;
    }
    uint64_t idle=ms-(s->entered?s->last:s->start);
    const char *why=NULL;
    if (fatal || last) {
        br_timeline.ended=true;
        if (fatal || br_timeline.detail) why=fatal?"fault":"end";
    } else if (s->failed && !br_timeline.error_reported) {
        why="initialization refused";
        br_timeline.error_reported=true;
    } else if (br_timeline.detail && !br_timeline.stalled && idle>=5000) {
        why="no observed presents for 5s (loading or suspended possible)";
        br_timeline.stalled=true;
    } else if (br_timeline.detail && !br_timeline.requested && ms-s->start>=12000) {
        why="checkpoint";
        br_timeline.requested=true;
    }
    // Report a state change once from the existing writer, never per frame.
    if (!why && br_bench.notice) {
        unsigned notice=br_bench.notice;
        br_bench.notice=0;
        BrMeasure m=br_bench.view.latest;
        br_trace_drop();
        int n=notice==2 ? snprintf(out,cap,"[measure] %u ms, %u frames, %u.%u FPS, P95 %u ms\n",
            m.elapsed,m.frames,m.fps10/10,m.fps10%10,m.p95) :
            snprintf(out,cap,"[measure] %s\n",notice==1?"started":"stopped before first sample");
        return n>0 && (size_t)n<cap ? (size_t)n : 0;
    }
    if (!why) { br_trace_drop();return 0; }
    BrTraceLog copy=*s;
    unsigned stats=br_trace_metrics();
    br_trace_drop();
    int n=snprintf(out,cap,"[graphics] %s +%llu ms | present calls %u, returned %u, idle %llu ms | p95 %u ms, slow %u | observed calls do not prove visible output\n",
        why,(unsigned long long)(ms-copy.start),copy.entered,copy.returned,(unsigned long long)idle,stats&65535,stats>>16);
    if (n<0 || (size_t)n>=cap) return 0;
    for (unsigned i=0;i<copy.count;++i) {
        BrTraceEvent e=copy.events[(copy.head+BR_TRACE_EVENTS-copy.count+i)%BR_TRACE_EVENTS];
        int w=!strcmp(e.event,"surface") ?
            snprintf(out+n,cap-n,"[graphics] +%u ms %s %ux%u\n",e.at,e.event,e.value>>16,e.value&65535) :
            snprintf(out+n,cap-n,"[graphics] +%u ms %s %u\n",e.at,e.event,e.value);
        if (w<0 || (size_t)w>=cap-(size_t)n) break;
        n+=w;
    }
    return (size_t)n;
}

#include "direct_session_report.h"
// A previous display or limiter observation cannot confirm a new request.
void br_reset_observations(void) {
    __atomic_store_n(&br_refresh,0,__ATOMIC_RELAXED);
    __atomic_store_n(&br_run_limit,0,__ATOMIC_RELAXED);
}
static inline void br_observe_limit(int fps) {
    unsigned encoded=fps>0 && fps<=120 ? 1u+(unsigned)fps : 1u;
    __atomic_store_n(&br_run_limit,encoded,__ATOMIC_RELAXED);
}
bool br_run_snapshot(BrRun *r,uint64_t ms) {
    if (!br_trace_take()) return false;
    const BrTraceLog *log=&br_timeline.log;
    if (!br_timeline.armed || ms<log->start) { br_trace_drop(); return false; }
    if (br_stream_take()) {
        r->read_bytes=br_stream.bytes; r->read_us=br_stream.us;
        r->reads=br_stream.reads; r->pauses=br_stream.pauses;
        r->worst_ms=br_stream.worst_ms; r->read_errors=br_stream.errors;
        r->hits=br_stream.hits; r->misses=br_stream.misses;
        br_stream_drop();
    }
    unsigned refresh=__atomic_load_n(&br_refresh,__ATOMIC_RELAXED);
    r->hz=refresh&255;
    r->vrr=refresh>>8;
    r->seconds=(uint32_t)((ms-log->start)/1000);
    r->calls=log->entered;
    r->size=log->size;
    r->samples=ms>=log->last && ms-log->last<3000 ? br_timeline.count : 0;
    r->timing=r->samples ? br_trace_metrics() : 0;
    r->fsr=__atomic_load_n(&br_run_filter,__ATOMIC_RELAXED);
    r->active=__atomic_load_n(&br_run_limit,__ATOMIC_RELAXED);
    br_trace_drop();
    return true;
}
