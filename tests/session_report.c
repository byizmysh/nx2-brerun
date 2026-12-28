#include <assert.h>
#include <unistd.h>
#include "direct_performance.h"
#include "direct_trace.h"
typedef uint64_t u64;
enum { InfoType_ProgramId=10, CUR_PROCESS_HANDLE=0 };
static int svcGetInfo(u64 *p,int t,int h,int i) {
    (void)h;(void)i;
    *p=t==10 ? 55 : t==31 ? 128<<20 : 60<<20;
    return 0;
}
const char *br_run_config(BrRun *r) {
    r->title=17; r->revision=8;
    r->classic=1;
    r->display=2;
    BrPerformance p={0};
    p.value[BR_PROFILE]=BR_FAST;
    br_run_request(r,p);
    return ".";
}
#include "direct_session_writer.inc"
int main(void) {
    br_run_poll(0,0,0);
    assert(!br_run_read(".",17,1).serial);
    br_activity_select(7,42);
    br_trace_begin(0,0);
    br_run_poll(1,0,0);
    // Polling before handoff must not delay the first valid checkpoint.
    assert(br_run_read(".",17,1).serial==1);
    br_refresh=120;
    br_stream_shader(1); br_stream_shader(0);
    br_stream_read(1000,50000,0);
    br_stream_read(100,49999,0);
    br_stream_read(40,100000,1);
    br_trace_size(1280,720);
    br_observe_limit(40);
    for(int i=1;i<=600;i++) { br_trace_present(25*i); br_trace_return(); br_run_poll(25*i,0,0); }
    BrRun r=br_run_read(".",17,1);
    assert(r.read_bytes==1100 && r.read_us==99999 && r.hits==1 && r.misses==1);
    assert(r.pauses==1 && r.reads==2 && r.read_errors==1 && r.worst_ms==50);
    assert(r.serial==2 && r.profile==BR_FAST && r.render==720 && r.host==55 && r.active==41);
    assert(r.timing==25 && r.samples>300 && r.limit_kib==131072 && r.peak_kib==61440);
    BrPerformance p={0};
    p.value[BR_PROFILE]=BR_FAST;
    assert(br_advice(&r,55,p,true)==BR_ADVICE_READ);
    assert(br_rate_advice(&r,8,BR_ADVICE_KEEP,true)==BR_ADVICE_READ);
    r.read_errors=0;
    assert(r.hz==120 && br_rate_advice(&r,8,BR_ADVICE_KEEP,true)==BR_ADVICE_KEEP);
    r.active=61;
    assert(br_rate_advice(&r,8,BR_ADVICE_KEEP,true)==BR_ADVICE_40);
    assert(br_rate_advice(&r,9,BR_ADVICE_KEEP,true)==BR_ADVICE_VERSION);
    r.hz=60; r.requested=40;
    assert(br_rate_advice(&r,8,BR_ADVICE_KEEP,true)==BR_ADVICE_RATE);
    r.hz=0;
    assert(br_rate_advice(&r,8,BR_ADVICE_KEEP,true)==BR_ADVICE_KEEP);
    r.requested=0;
    r.timing=40 | (18<<16);
    assert(br_advice(&r,55,p,true)==BR_ADVICE_STABLE);
    assert(br_advice(&r,55,p,false)==BR_ADVICE_LIMIT);
    BrPerformance custom={.value={[BR_PROFILE]=BR_CUSTOM}};
    BrRun old=r;
    br_run_request(&old,custom);
    custom.value[BR_RENDER]=5;
    assert(br_advice(&old,55,custom,true)==BR_ADVICE_PROFILE);
    assert(br_advice(&r,56,p,true)==BR_ADVICE_HOST);
    r.peak_kib=r.limit_kib;
    assert(br_advice(&r,55,p,true)==BR_ADVICE_MEMORY);
    r.samples=40;
    assert(br_advice(&r,55,p,true)==BR_ADVICE_LOW);
    r.state=BR_RUN_FAULT;
    assert(br_advice(&r,55,p,true)==BR_ADVICE_FAULT);
    assert(!br_run_read(".",18,1).serial && !br_run_read(".",17,0).serial);
    br_run_poll(15030,1,0);
    BrActivity activity;
    assert(br_activity_read(".",17,&activity) && activity.serial==2 && activity.count==2);
    assert(activity.rows[1].uid[0]==7 && activity.rows[1].uid[1]==42 && activity.rows[1].sessions==1);
    assert(activity.rows[1].presented_ms==14975 && activity.rows[1].observed_ms==15030);
    br_activity_select(0,0);
    r=br_run_read(".",17,1);
    assert(r.serial==3 && r.state==BR_RUN_END);
    assert(!truncate("direct-run.1",9));
    assert(br_run_read(".",17,1).serial==2);
    assert(!unlink("direct-run.1") && !symlink("direct-run.0","direct-run.1"));
    r.serial=2;
    assert(!br_run_save(".",&r));
    r.peak_kib++;
    assert(!br_run_valid(&r));
    assert(!unlink("direct-run.1"));
    // A new handoff has no surface, FPS cap, FSR state or timing history yet.
    br_run_filter=5;
    br_trace_begin(16000,0);
    BrRun fresh={0};
    assert(br_run_snapshot(&fresh,16001));
    assert(!fresh.active && !fresh.fsr && !fresh.samples && !fresh.timing && !fresh.size);
    br_run_poll(16001,0,0);
    r=br_run_read(".",17,1);
    assert(!r.previous_p95 && !r.previous_misses && !r.hits && !r.reads);
    assert(r.serial==3 && !r.calls && !r.active && r.state==BR_RUN_CHECKPOINT);
    br_refresh=120;
    br_trace_size(1280,720);
    br_observe_limit(40);
    for(int i=1;i<=600;i++) { br_trace_present(16000+25*i); br_trace_return(); br_run_poll(16000+25*i,0,0); }
    r=br_run_read(".",17,1);
    // The preceding run contained a short read and cannot be a baseline.
    assert(r.serial==4 && !r.previous_p95 && !r.previous_misses && r.timing==25);
    assert(!r.read_errors);
    BrRun changed=r;
    assert(br_runs_match(&r,&changed));
#define DIFFERENT(field,value) changed=r; changed.field=value; assert(!br_runs_match(&r,&changed))
    DIFFERENT(size,0); DIFFERENT(hz,60); DIFFERENT(vrr,1); DIFFERENT(active,31);
    DIFFERENT(settings,r.settings+1); DIFFERENT(samples,179); DIFFERENT(host,56);
    DIFFERENT(revision,9); DIFFERENT(display,1); DIFFERENT(seconds,11);
    DIFFERENT(state,BR_RUN_FAULT);
    DIFFERENT(read_errors,1);
    assert(!br_runs_match(&changed,&r));
#undef DIFFERENT
    br_run_poll(31010,0,1);
    r=br_run_read(".",17,1);
    assert(r.serial==5 && r.state==BR_RUN_FAULT && !r.previous_p95);
    br_run_poll(31011,1,0);
    assert(br_run_read(".",17,1).state==BR_RUN_FAULT);
    // A terminal write may encounter a transient SD error. Only one subsequent
    // terminal callback may retry it, without replacing the fault with a clean exit.
    br_trace_begin(32000,0);
    br_run_poll(32001,0,0);
    assert(br_run_read(".",17,1).serial==6);
    assert(!unlink("direct-run.1") && !mkdir("direct-run.1",0700));
    br_run_poll(32002,0,1);
    assert(br_run_read(".",17,1).serial==6);
    assert(!rmdir("direct-run.1"));
    br_run_poll(32003,1,0);
    r=br_run_read(".",17,1);
    assert(r.serial==7 && r.state==BR_RUN_FAULT);
    br_run_poll(32004,1,0);
    assert(br_run_read(".",17,1).serial==7);
    // If the presentation lock is already held, report the terminal event
    // using this session's last sample, without waiting on the rendering thread.
    br_trace_begin(33000,0);
    br_run_poll(33001,0,0);
    assert(br_trace_take());
    br_run_poll(35000,1,1);
    br_trace_drop();
    r=br_run_read(".",17,1);
    assert(r.serial==9 && r.state==BR_RUN_FAULT && r.seconds==2);
    // No busy-loop on a persistent storage failure.
    br_trace_begin(37000,0);
    br_run_poll(37001,0,0);
    assert(!unlink("direct-run.1") && !mkdir("direct-run.1",0700));
    br_run_poll(37002,1,0);
    br_run_poll(37003,1,0);
    assert(!rmdir("direct-run.1"));
    for (int i=0;i<100;i++) br_run_poll(38000+i,1,0);
    assert(br_run_read(".",17,1).serial==10);
    br_trace_begin(39000,0);
    br_run_poll(39001,1,0);
    r=br_run_read(".",17,1);
    assert(r.serial==11 && r.state==BR_RUN_END && !r.calls && !r.reads);
    // With the same display and two clean reads comparisons are still useful.
    for (unsigned n=0;n<2;n++) {
        uint64_t start=40000+16000*n;
        br_trace_begin(start,0);
        br_run_poll(start+1,0,0);
        br_refresh=120;
        br_trace_size(1280,720);
        br_observe_limit(40);
        br_stream_read(4096,16000,0);
        br_stream_shader(0);
        for (int i=1;i<=600;i++) {
            br_trace_present(start+25*i);
            br_trace_return();
        }
        br_run_poll(start+15000,1,0);
        r=br_run_read(".",17,1);
        assert(r.state==BR_RUN_END && r.timing==25);
        if (n) assert(r.previous_p95==25 && r.previous_worst==16 && r.previous_misses==1);
    }
    br_reset_observations();
    assert(br_run_snapshot(&fresh,71001) && !fresh.active && !fresh.hz && !fresh.vrr);
    assert(sizeof(BrRun)==176 && offsetof(BrRun,checksum)==168);
    // Simulate a 1.3-43 record whose unused tail padding contains nonzero data.
    char path[832];
    assert(br_run_path(path,sizeof path,".",r.serial&1));
    r.power=UINT32_MAX;
    FILE *file=fopen(path,"wb");
    assert(file && fwrite(&r,1,sizeof r,file)==sizeof r && !fclose(file));
    BrRun prior=br_run_read(".",17,1);
    assert(prior.serial==r.serial && !prior.power && prior.previous_p95==25);
    r.power=BR_RUN_RESTART;
    assert(br_run_save(".",&r));
    bool consecutive=false;
    BrRun current=br_run_read_checked(".",17,1,&consecutive);
    assert(consecutive && current.power==BR_RUN_RESTART && current.serial==prior.serial+1);
    assert(!br_runs_match(&current,&prior));
    current.power=0;
    assert(!br_run_valid(&current));
    puts("PASS legacy report padding, adjacent checkpoints and stale observation reset");
    puts("PASS clean comparison and skipped run after read errors");
    puts("PASS bounded terminal retry, latched fault, busy display and fresh session");
    puts("PASS telemetry, checkpoint cadence, measured limiter, fault isolation");
}
