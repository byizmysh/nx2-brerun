// SPDX-License-Identifier: GPL-2.0-only
#include "direct_session_report.h"
#include "game_activity.h"
extern uint64_t br_activity_frames(void);
static uint64_t br_activity_uid[2];
void br_activity_select(uint64_t low,uint64_t high) {
    br_activity_uid[0]=low;
    br_activity_uid[1]=high;
}
#ifdef __SWITCH2__
#include "direct_sensors.inc"
extern bool br_power_poll(uint64_t);
extern void br_reset_observations(void);
#endif
// Existing log worker only. Never call filesystem services from a present callback.
extern unsigned br_run_generation(void);
extern uint64_t br_run_handoff_time(void);
extern bool br_run_snapshot(BrRun *,uint64_t);
extern const char *br_run_config(BrRun *);
// Compare only substantial samples on the same host, output and effective settings.
// A backend with no refresh reporting can still be compared with itself.
static bool br_runs_match(const BrRun *r,const BrRun *prev) {
    return !r->read_errors && !prev->read_errors &&
        r->revision && r->revision==prev->revision && r->host && r->host==prev->host &&
        r->display && r->display==prev->display && r->hz==prev->hz && r->vrr==prev->vrr &&
        r->requested==prev->requested && r->power==prev->power && !(r->power&BR_RUN_RESTART) &&
        r->size==prev->size && r->active==prev->active && r->settings==prev->settings &&
        prev->state!=BR_RUN_FAULT && r->samples>=180 && prev->samples>=180 &&
        r->seconds>=12 && prev->seconds>=12 && (r->timing&65535) && (prev->timing&65535);
}
static void br_run_poll(uint64_t ms,int last,int fault) {
    static BrRun record, previous;
    static BrActivitySession activity;
    static uint64_t next,save_at;
    static bool ended, terminal_fault;
    static unsigned session, terminal_attempts;
    const unsigned generation=br_run_generation();
    if (!generation) return;
    if (session!=generation) {
        session=generation;
        memset(&record,0,sizeof record);
        next=save_at=0;
        ended=terminal_fault=false;
        terminal_attempts=0;
    }
    const bool terminal=last || fault;
    if (ended || (!terminal && (terminal_attempts || ms<next))) return;
    if (terminal) {
        if (terminal_attempts>=2) return;
        ++terminal_attempts;
        terminal_fault|=fault!=0;
        fault=terminal_fault;
    }
    if (!br_run_snapshot(&record,ms)) {
        // The renderer can still own its lock on the last callback. Keep the
        // most recent totals, but do not publish stale frame timings as recent.
        if (!terminal) return;
        uint64_t start=br_run_handoff_time();
        if (ms<start) return;
        record.seconds=(uint32_t)((ms-start)/1000);
        record.timing=record.samples=0;
    }
    if (generation!=br_run_generation()) return;
#ifdef __SWITCH2__
    if (!terminal && br_power_poll(ms)) {
        br_reset_observations();
        record.active=record.hz=record.vrr=0;
    }
    if (!last && !fault) {
        extern int br_measure_sampling(void);
        extern void br_measure_room(unsigned,unsigned);
        if (br_measure_sampling()) {
            u64 cap=0,held=0;
            unsigned ram=0,gpu=0;
            if (!svcGetInfo(&cap,InfoType_TotalMemorySize,CUR_PROCESS_HANDLE,0) && cap &&
                !svcGetInfo(&held,InfoType_UsedMemorySize,CUR_PROCESS_HANDLE,0) && cap>=held)
                ram=1+(unsigned)((cap-held)>>20);
            if (!svcGetInfo(&cap,31,CUR_PROCESS_HANDLE,0) && cap &&
                !svcGetInfo(&held,32,CUR_PROCESS_HANDLE,0) && cap>=held)
                gpu=1+(unsigned)((cap-held)>>20);
            br_measure_room(ram,gpu);
        }
        br_sensor_poll(&record,ms,!next);
    }
#endif
    next=ms+2000;
    const char *dir=br_run_config(&record);
    if (!dir || !*dir || !record.title) return;
    if (!save_at) {
        previous=br_run_read(dir,record.title,record.classic);
        record.serial=previous.serial;
        br_activity_begin(&activity,dir,record.title,br_activity_uid,br_run_handoff_time());
        u64 host=0;
        if (!svcGetInfo(&host,InfoType_ProgramId,CUR_PROCESS_HANDLE,0)) record.host=host;
    }
#ifdef BR_CLASSIC_METER
    record.peak_kib=br_meter.run.peak_kib;
    record.limit_kib=br_meter.run.limit_kib;
#else
    u64 used=0,limit=0;
    if (!svcGetInfo(&limit,31,CUR_PROCESS_HANDLE,0) && limit && limit<=(16384ull<<20) &&
        !svcGetInfo(&used,32,CUR_PROCESS_HANDLE,0) && used<=limit) {
        record.limit_kib=(uint32_t)((limit+1023)>>10);
        unsigned peak=(unsigned)((used+1023)>>10);
        if (record.peak_kib<peak || record.peak_kib>record.limit_kib) record.peak_kib=peak;
    }
#endif
    br_activity_poll(&activity,ms);
    if (!last && !fault && ms<save_at) return;
    const bool comparable=!fault && br_runs_match(&record,&previous);
    record.previous_p95=comparable ? previous.timing&65535 : 0;
    record.previous_worst=comparable ? previous.worst_ms : 0;
    record.previous_hits=comparable ? previous.hits : 0;
    record.previous_misses=comparable ? previous.misses : 0;
    record.state=fault ? BR_RUN_FAULT : last ? BR_RUN_END : BR_RUN_CHECKPOINT;
    // First handoff, first useful sample and then at most one write per minute.
    if (generation!=br_run_generation()) return;
#if defined(BR_RECORD_HEAP) && __has_include(<switch2/memory/heap.h>)
    extern void br_loader_checkpoint(BrRun *,int);
    br_loader_checkpoint(&record,terminal);
#endif
    bool saved=br_run_save(dir,&record);
    if ((save_at || terminal) && generation==br_run_generation())
        br_activity_save(&activity,dir,br_activity_frames());
    // No sleeps or retry loop on exit. A later close notification may retry
    // one failed terminal write and can never downgrade a fault to a clean exit.
    ended=terminal && saved;
    // Retry a transient card error on a bounded schedule, never at frame rate.
    save_at=ms+(saved && save_at ? 60000 : 12000);
}
