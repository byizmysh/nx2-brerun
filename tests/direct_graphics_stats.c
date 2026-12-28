// The real Switch 1 Direct sampler and on-card records, with a simulated host.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "host_graphics.h"
typedef uint64_t u64;
typedef uint32_t u32;
#define CUR_PROCESS_HANDLE 1
#define R_SUCCEEDED(rc) ((rc)==0)
#define R_FAILED(rc) ((rc)!=0)
#define armGetSystemTick() now
#define armTicksToNs(t) (t)
#define armNsToTicks(t) (t)
#define SECOND UINT64_C(1000000000)
#define MIB UINT64_C(1048576)
static u64 now,limit,used;
static u32 nx2_shown;
static int unavailable;
static unsigned queries,video;
int br_movie_output_failed(void) {return video&1;}
int br_media_audio_waiting(void) {return video&2;}
int br_player_output_stalled(void) {return video&4;}
const char *br_menu="sdmc:/app.nro";
u64 br_expected=UINT64_C(0x0100000000010000),nx2_game_title_id;
static int svcGetInfo(u64 *out,int which,int handle,int flags) {
    assert((which==31 || which==32) && handle==1 && !flags);
    ++queries;
    *out=which==31 ? limit : used;
    return unavailable;
}
static const char *nx2_home(void) {return "/data";}
bool iz_app_data_path(const char *self,const char *leaf,char *out,size_t room) {
    assert(!strcmp(self,br_menu));
    int n=snprintf(out,room,"sdmc:/%s",leaf);
    return n>0 && (size_t)n<room;
}
#include "switch1/direct_graphics_stats.inc"
static const char *root="sdmc:/data";
static const char *notice="sdmc:/" BR_GRAPHICS_NOTICE;
static void start(unsigned budget) {
    memset(&br_meter,0,sizeof br_meter);
    now=SECOND;nx2_shown=1;unavailable=0;video=queries=0;
    limit=budget*MIB;used=19*MIB;nx2_game_title_id=br_expected;
    br_graphics_main_id("0123456789ABCDEF");
    br_graphics_poll(now,0,0);
}
static void poll(int last,int fatal) {now+=SECOND;br_graphics_poll(now,last,fatal);}
int main(void) {
    assert(!mkdir("sdmc:",0700) && !mkdir(root,0700));
    BrGraphicsRecord rec,old;
    start(320);used=88*MIB;br_graphics_observe(limit,used);poll(0,0);
    assert(queries==2);
    used=46*MIB;poll(1,0);
    assert(br_graphics_latest(root,br_expected,&rec) && !rec.failed);
    assert(rec.peak_kib==88*1024 && rec.limit_kib==320*1024);
    assert(!br_graphics_latest(root,br_expected+4096,&old));
    char label[96];
    BrGraphicsHistory h=br_direct_graphics_history(root,br_expected);
    assert(h.recorded && !h.exhausted && strstr(br_direct_graphics_label(h,label),"88 / 320 MiB"));
    // Sample at most once per two seconds. A growing peak does not turn
    // every sample into a write, and a steady peak never grows the journal.
    start(64);
    uint64_t serial=br_meter.run.serial;
    for (unsigned i=1;i<=120;++i) {
        used+=1024;
        poll(0,0);
        assert(br_meter.run.serial==serial+i/30);
    }
    assert(queries==62);
    for (unsigned i=0;i<120;++i) poll(0,0);
    assert(br_meter.run.serial==serial+4);
    // Accepted audio buffers without a start and a single video wake are
    // significant only with the decoder error and advancing presentation.
    for (video=0;video<7;++video) {
        for (int i=0;i<12;++i) { nx2_shown+=60; poll(0,0); }
        assert(!br_session_alert() && !br_session_banner());
    }
    for (int i=0;i<12;++i) poll(0,0);
    assert(!br_session_alert());
    for (int i=0;i<8;++i) { nx2_shown+=60; poll(0,0); }
    assert(br_session_alert()==BR_VIDEO_STALLED && br_session_banner()==BR_VIDEO_STALLED);
    br_session_dismiss(); poll(0,0); poll(0,0);
    assert(br_session_alert()==BR_VIDEO_STALLED && !br_session_banner());
    video=1; poll(0,0); poll(0,0);
    assert(!br_session_alert() && !br_graphics_read(notice,&old));
    // A live, low-headroom video stall is distinct from a pool crash.
    start(64); video=7; used=limit-2560*1024;
    for (int i=0;i<34;++i) { nx2_shown+=60; poll(0,0); }
    assert(br_graphics_latest(root,br_expected,&rec) && rec.video_stalled && !rec.failed);
    h=br_direct_graphics_history(root,br_expected);
    assert(h.stalled_limit==64 && h.observed==62 && !h.exhausted && !br_graphics_read(notice,&old));
    video=0; poll(0,0); poll(0,0); poll(1,0);
    assert(br_graphics_latest(root,br_expected,&rec) && !rec.video_stalled && !rec.failed);
    start(64); used=limit; br_graphics_pool_result(0);
    for (int i=0;i<10;++i) {
        assert(!br_session_alert());
        nx2_shown+=60; poll(0,0);
    }
    assert(br_session_alert()==BR_POOL_REFUSED);
    br_graphics_pool_result(1); poll(0,0); poll(0,0);
    assert(!br_session_alert() && !br_session_banner() && !br_graphics_read(notice,&old));
    br_graphics_pool_result(0); used=50*MIB; poll(0,0); poll(0,0);
    used=limit;
    for (int i=0;i<12;++i) { nx2_shown+=60; poll(0,0); }
    assert(!br_session_alert());
    // A session without a build ID may show a hint, but must not publish
    // or overwrite a game's history.
    assert(br_graphics_latest(root,br_expected,&old));
    memset(&br_meter,0,sizeof br_meter);
    video=7;
    for (int i=0;i<12;++i) { nx2_shown+=60; poll(0,0); }
    assert(br_session_banner()==BR_VIDEO_STALLED);
    poll(1,0);
    assert(br_graphics_latest(root,br_expected,&rec) && rec.serial==old.serial);
    // A previous larger peak, a near-full budget and failed allocations
    // followed by a recovery must never become a crash notice.
    start(64);used=61*MIB;br_graphics_pool_result(0);poll(1,1);
    assert(!br_graphics_read(notice,&old));
    h=br_direct_graphics_history(root,br_expected);
    assert(h.observed==61 && h.recorded_limit==64 && !h.exhausted);
    start(64);used=limit;br_graphics_pool_result(0);br_graphics_pool_result(1);poll(1,1);
    assert(!br_graphics_read(notice,&old));
    start(64);used=limit;br_graphics_pool_result(0);nx2_shown++;poll(1,1);
    assert(!br_graphics_read(notice,&old));
    start(64);used=limit;br_graphics_pool_result(0);now+=6*SECOND;poll(1,1);
    assert(!br_graphics_read(notice,&old));
    start(64);used=limit;br_graphics_pool_result(0);poll(1,0);
    assert(!br_graphics_read(notice,&old));
    start(64);used=limit;unavailable=1;br_graphics_pool_result(0);poll(1,1);
    assert(!br_graphics_read(notice,&old));
    // The failed pool, exact limit and immediate termination must all agree.
    start(64);used=limit;br_graphics_pool_result(0);used=0;poll(1,1);
    assert(br_graphics_read(notice,&rec) && rec.failed && rec.peak_kib==65536);
    assert(br_graphics_consume(notice,root,&rec));
    assert(!br_graphics_consume(notice,root,&rec));
    // A newer session supersedes the old crash and a torn write never
    // destroys the previous complete measurement.
    assert(br_graphics_write(notice,&rec));
    start(128);used=75*MIB;poll(1,0);
    assert(!br_graphics_consume(notice,root,&rec));
    assert(br_graphics_latest(root,br_expected,&rec) && !rec.failed && rec.peak_kib==75*1024);
    char path[768];
    assert(br_graphics_path(root,(rec.serial+1)&1,path));
    FILE *f=fopen(path,"wb");assert(f);fputs("short",f);assert(!fclose(f));
    assert(br_graphics_latest(root,br_expected,&old) && rec.serial==old.serial);
    old.peak_kib++;
    assert(!br_graphics_valid(&old));
    assert(!unlink(path) && !symlink("../app.nro",path));
    assert(!br_graphics_publish(root,&rec));
    assert(access("sdmc:/app.nro",F_OK)!=0);
    puts("PASS Direct graphics sampling, peak persistence, recovery, fatal correlation, one-time report, damaged records");
}
