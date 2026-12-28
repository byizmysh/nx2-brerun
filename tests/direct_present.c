// Exercise the real Direct overlay policy against a deterministic NVN stub.
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
typedef uint64_t u64;
typedef uint32_t u32;
typedef uint8_t u8;
typedef u64 (*FnN)(u64,u64,u64,u64,u64,u64);
#define FN(name) static u64 name(u64 a,u64 b,u64 c,u64 d,u64 e,u64 f)
static unsigned restored, routes, failures;
static void nx2_log(const char *fmt, ...) {
    if (strstr(fmt,"recreated")) ++restored;
    if (strstr(fmt,"restricted present queue")) ++routes;
    if (strstr(fmt,"no graphics queue")) ++failures;
}
static void nx2_spin_lock(u32 *p) { assert(!*p); *p=1; }
static void nx2_spin_unlock(u32 *p) { assert(*p); *p=0; }
static unsigned used, cleared, syncs, dropped, fail;
static u64 calls[16], submitter, tag;
static void *fps_device=(void *)1;
FN(nop) { return 1; }
static u64 queue_size=8192;
FN(size) { return queue_size; }
FN(flags) { return a; }
FN(sync_make) { return ++syncs != fail; }
FN(sync_drop) { ++dropped; return 1; }
FN(submit) {
    calls[used++]=1;
    assert(b==1);
    submitter=a;
    tag=*(u64 *)c;
    return 0;
}
FN(fence) { calls[used++]=2; assert(d==1); return 0; }
FN(flush) { calls[used++]=3; return 0; }
FN(wait) { calls[used++]=4; return 0; }
static void *lookup(void *dev, const char *key) {
    if (!strcmp(key,"nvnQueueBuilderGetFlags")) return flags;
    if (!strcmp(key,"nvnQueueBuilderGetQueueMemorySize")) return size;
    if (!strcmp(key,"nvnQueueWaitSync")) return wait;
    if (!strcmp(key,"nvnSyncFinalize")) return sync_drop;
    if (strstr(key,"WindowBuilder")) return NULL;
    return nop;
}
static void *(*real_get)(void *, const char *)=lookup;
enum { OV_RB_AT=0, HUD_BYTES=0, NX2_OVERLAY_POOL=512<<10 };
static u8 memory[NX2_OVERLAY_POOL];
static struct {
    FnN sync_init, submit, fence, flush;
    u8 *storage;
    u64 gpu_queue;
    int gstarted;
} fps={sync_make,submit,fence,flush,memory,60,1};
#include "switch1/direct_windows.inc"
#include "switch1/direct_present.inc"
static void br_reset_window(unsigned slot, u64 window) {
    assert(fps_wins[slot].window == window);
    ++cleared;
}
int main(void) {
    u64 textures[] = {11,12};
    assert(!br_can_capture(0,10,100));
    br_remember_textures(1,2,textures);
    fps_window_made(9,1);
    fps_wins[0].pf = 7;
    textures[0] = 21;
    br_remember_textures(1,2,textures);
    fps_window_made(10,1);
    assert(fps_wins[0].tex[0] == 11 && fps_wins[1].tex[0]==21);
    for (u64 i=2; i<40; ++i) {
        textures[0]=100+i;
        br_remember_textures(i,2,textures);
        fps_window_made(9,i);
        assert(fps_wins_count==2 && fps_wins[0].tex[0]==100+i && !fps_wins[0].pf);
    }
    assert(cleared==38 && restored==4);
    br_present_tick=20;
    assert(br_can_capture(0,21,100) && !br_can_capture(0,200,100) && br_can_capture(1,200,100));
    br_remember_textures(41,9,textures);
    fps_window_made(9,41);
    assert(!fps_wins[0].window && !br_can_capture(0,22,100));
    br_window_closed(10);
    assert(!fps_wins_count);
    br_remember_textures(42,2,textures);
    fps_window_made(11,42);
    fps_window_made(12,42);
    assert(fps_wins_count==2);
    br_window_closed(11);
    br_window_closed(12);
    fps_window_made(12,42);
    assert(!fps_wins_count); // No references to the previous builder's textures.
    assert(restored==4);
    br_queue_seen(60,4);
    assert(!fps.gpu_queue && !fps.gstarted);
    queue_size=BR_QUEUE_BYTES+1;
    assert(!br_can_present(60) && !syncs && br_present.required==queue_size);
    assert(!strcmp(br_present.failure,"queue memory"));
    br_present.ready=0;
    queue_size=8192;
    fail=3;
    for(unsigned i=0; i<7200; ++i) assert(!br_can_present(60));
    assert(dropped==2 && routes==2 && failures==2 && syncs==3);
    assert(!strcmp(br_present.failure,"sync initialization"));
    br_copy(60,111);
    assert(!used);
    br_queue_seen(60,3);
    assert(br_can_present(60));
    br_copy(60,112);
    assert(used==1 && submitter==60 && tag==112);
    br_present.ready=0;
    br_queue_seen(60,16);
    for(unsigned i=0; i<7200; ++i) assert(br_can_present(60));
    assert(routes==3 && failures==2 && br_present.required==8192);
    const u64 sequence[]={2,3,4,1,2,3,4};
    for (unsigned i=0; i<20; ++i) {
        used=0;
        br_copy(60,i+1);
        assert(used==7 && !memcmp(sequence,calls,sizeof sequence));
        assert(submitter==(u64)br_present.commands && tag==i+1);
    }
    br_queue_seen(60,0);
    assert(!br_restricted(60));
    puts("PASS window replacement, key pass-through, failed queue setup, fenced graphics copies");
}
