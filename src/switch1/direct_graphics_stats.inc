// SPDX-License-Identifier: GPL-2.0-only
// Switch 1 Direct. The existing log writer owns all filesystem operations.
// Graphics threads share existing readings and the final allocation result.
#include "../graphics_record.h"
#include "direct_media.h"
#include "direct_session.h"
extern const char *br_menu;
extern u64 br_expected;
extern bool iz_app_data_path(const char *,const char *,char *,size_t);
static struct {
    BrGraphicsRecord run;
    char data[704];
    uint64_t next_sample, next_write;
    uint64_t failure_tick;
    uint32_t failure_frame;
    uint32_t saved_peak, observed_kib;
    BrDirectSession session;
    unsigned alert, banner;
    bool started, saved, notified, saved_stall;
} br_meter;

unsigned br_session_alert(void) {
    return __atomic_load_n(&br_meter.alert,__ATOMIC_ACQUIRE);
}
unsigned br_session_banner(void) {
    return __atomic_load_n(&br_meter.banner,__ATOMIC_ACQUIRE);
}
void br_session_dismiss(void) {
    __atomic_store_n(&br_meter.banner,BR_SESSION_OK,__ATOMIC_RELEASE);
}

// Reuse the panel and frame counter's samples. No file I/O or new
// system queries on the presentation thread. The process budget is fixed.
void br_graphics_observe(uint64_t limit,uint64_t used) {
    if (!limit || (limit&1023) || limit>(16384ull<<20) || used>limit) return;
    uint32_t peak=__atomic_load_n(&br_meter.observed_kib,__ATOMIC_RELAXED);
    const uint32_t kib=(uint32_t)((used+1023)>>10);
    while (kib>peak && !__atomic_compare_exchange_n(&br_meter.observed_kib,&peak,kib,
           false,__ATOMIC_RELAXED,__ATOMIC_RELAXED)) {}
}

// Called while loading main, before the writer starts.
void br_graphics_main_id(const char *id) {
    size_t n=strnlen(id,65);
    if (n>=16 && n<=64 && !(n&1)) memcpy(br_meter.run.build,id,n+1);
}

void br_graphics_pool_result(int success) {
    if (success) {
        __atomic_store_n(&br_meter.failure_tick,0,__ATOMIC_RELEASE);
        return;
    }
    u64 limit=0,used=0;
    if (R_FAILED(svcGetInfo(&limit,31,CUR_PROCESS_HANDLE,0)) ||
        R_FAILED(svcGetInfo(&used,32,CUR_PROCESS_HANDLE,0)) || !limit || limit!=used) return;
    __atomic_store_n(&br_meter.failure_frame,__atomic_load_n(&nx2_shown,__ATOMIC_RELAXED),__ATOMIC_RELAXED);
    __atomic_store_n(&br_meter.failure_tick,armGetSystemTick(),__ATOMIC_RELEASE);
}

static bool br_graphics_start(void) {
    BrGraphicsRecord *r=&br_meter.run;
    if (!br_menu || !r->build[0] || !br_expected || nx2_game_title_id!=br_expected ||
        (br_expected>>56)!=1 || (br_expected&4095)) return false;
    int n=snprintf(br_meter.data,sizeof br_meter.data,"sdmc:%s",nx2_home());
    if (n<=6 || (size_t)n>=sizeof br_meter.data) return false;
    BrGraphicsRecord previous;
    br_graphics_latest(br_meter.data,br_expected,&previous);
    r->serial=previous.serial;
    r->title=br_expected;
    r->version=1;
    return true;
}

static void br_graphics_poll(uint64_t tick,int last,int fatal) {
    if (br_meter.notified || (!last && tick<br_meter.next_sample)) return;
    br_meter.next_sample=tick+armNsToTicks(2000000000ull);
    if (!br_meter.started) {
        br_meter.started=true;
        // A missing build ID disables persistence only. An in-game hint
        // must not depend on the presence of a writable directory.
        (void)br_graphics_start();
    }
    BrGraphicsRecord *r=&br_meter.run;
    u64 limit=(u64)r->limit_kib<<10,used=0;
    const bool sampled=(limit || R_SUCCEEDED(svcGetInfo(&limit,31,CUR_PROCESS_HANDLE,0))) &&
        R_SUCCEEDED(svcGetInfo(&used,32,CUR_PROCESS_HANDLE,0)) &&
        limit && !(limit&1023) && limit<=(16384ull<<20) && used<=limit;
    if (sampled) {
        r->limit_kib=(u32)(limit>>10);
        br_graphics_observe(limit,used);
    }
    uint32_t peak=__atomic_load_n(&br_meter.observed_kib,__ATOMIC_RELAXED);
    if (peak>r->peak_kib && peak<=r->limit_kib) r->peak_kib=peak;
    uint64_t failure=__atomic_load_n(&br_meter.failure_tick,__ATOMIC_ACQUIRE);
    if (!last) {
        if (failure && sampled && used<limit) {
            // A later refill must not revive an old refusal.
            __atomic_compare_exchange_n(&br_meter.failure_tick,&failure,0,false,
                                        __ATOMIC_RELAXED,__ATOMIC_RELAXED);
            failure=0;
        }
        const bool stalled=br_movie_output_failed() && br_media_audio_waiting() && br_player_output_stalled();
        const uint64_t ms=armTicksToNs(tick)/1000000;
        unsigned alert=br_session_step(&br_meter.session,ms,
            __atomic_load_n(&nx2_shown,__ATOMIC_RELAXED),stalled,failure && sampled && used==limit);
        // Different from a fatal pool refusal. A high peak alone is
        // insufficient. The VP9 fault, audio wait and live pressure must overlap.
        if (!stalled) r->video_stalled=0;
        else if (alert==BR_VIDEO_STALLED && sampled && limit-used<=(4ull<<20))
            r->video_stalled=1;
        if (alert!=br_session_alert()) {
            __atomic_store_n(&br_meter.banner,alert,__ATOMIC_RELEASE);
            __atomic_store_n(&br_meter.alert,alert,__ATOMIC_RELEASE);
        }
    }
    if (!r->title || !r->limit_kib) return;
    // Do not infer a crash from a previous peak, a stalled movie, a successful
    // fallback allocation, a normal HOME close, or a later unrelated error.
    if (fatal && failure && tick>=failure && armTicksToNs(tick-failure)<=5000000000ull &&
        __atomic_load_n(&br_meter.failure_frame,__ATOMIC_RELAXED)==__atomic_load_n(&nx2_shown,__ATOMIC_RELAXED)) {
        r->failed=1;
        r->peak_kib=r->limit_kib;
    }
    if ((!last && tick<br_meter.next_write) ||
        (!r->failed && br_meter.saved && br_meter.saved_peak==r->peak_kib &&
         br_meter.saved_stall==r->video_stalled)) return;
    br_meter.next_write=tick+armNsToTicks(30000000000ull);
    if (!br_graphics_publish(br_meter.data,r)) return;
    br_meter.saved=true;
    br_meter.saved_peak=r->peak_kib;
    br_meter.saved_stall=r->video_stalled;
    if (r->failed) {
        char file[768];
        if (iz_app_data_path(br_menu,BR_GRAPHICS_NOTICE,file,sizeof file))
            br_meter.notified=br_graphics_write(file,r);
    }
}
