// SPDX-License-Identifier: GPL-2.0-only
// Exercise the compiled frame-boundary path with an instrumented fake driver.
#include "direct_render.h"
#include <assert.h>
#include <stdio.h>
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
typedef int16_t s16;
enum { FORCE_TEXS=2, FT_TWIN=8,FT_CAND=4, TRY_RES=2, TRY_FPS=3, PAGE_RES=4, PAGE_FPS=5 };
static int br_refused_height,br_render_no_pool,nx2_res_force,nx2_fps_force,nx2_res_storage=1;
static int nx2_compat=1;
static int drains,unregistered,release_count;
static u64 ticks;
#define armGetSystemTick() (++ticks)
#define armGetSystemTickFreq() 60
#define nx2_log(...) ((void)0)
static int force_procs(void) { return 1; }
typedef struct { int tex,kind,made; u64 twin; } Texture;
static Texture force_tex[FORCE_TEXS];
static u64 finish(u64 q,u64 a,u64 b,u64 c,u64 d,u64 e) {
    (void)a;(void)b;(void)c;(void)d;(void)e;
    assert(q==17);
    drains++;
    return 0;
}
static u64 destroy(u64 texture,u64 a,u64 b,u64 c,u64 d,u64 e) {
    (void)a;(void)b;(void)c;(void)d;(void)e;
    assert(texture==88 && unregistered);
    release_count++;
    return 0;
}
static void force_register(Texture *t,int value) {
    assert(t->kind==FT_CAND && !value && drains);
    unregistered++;
}
typedef u64 (*Fn)(u64,u64,u64,u64,u64,u64);
static struct {
    int seen,seen2,native,applied,chosen,full,out,lock,dirty,used,nmem,twins;
    u64 reset_at;
    Fn finish,t_final,barrier;
} force={.finish=finish,.t_final=destroy};
static struct { int state; u64 cmd; Fn end,submit; } fps;
static void ov_begin(void) { assert(0); }
static void nx2_spin_lock(int *lock) { assert(!*lock);*lock=1; }
static void force_unlock(void) { assert(force.lock);force.lock=0; }
static struct { int page,sel,top; } menu;
#include "render_runtime.inc"
int main(void) {
    assert(try_armed==-1);
    menu.sel=8;
    choose(1);
    assert(try_armed==8 && nx2_res_force==0);
    choose(1);
    assert(nx2_res_force==2160 && try_armed==-1);
    menu.sel=3;
    choose(0);
    assert(try_armed==3 && nx2_fps_force==0);
    choose(0);
    assert(nx2_fps_force==120 && try_armed==-1);
    force.native=720;
    open_choice(TRY_RES);
    assert(menu.page==PAGE_RES && menu.sel==8 && try_heights[menu.sel]==2160);
    open_choice(TRY_FPS);
    assert(menu.page==PAGE_FPS && menu.sel==3 && try_rates[menu.sel]==120);
    nx2_res_storage=0;
    assert(res_waiting() && !br_render_fallback());
    br_render_no_pool=1;
    assert(!res_waiting() && br_render_fallback());
    force_tick(17);
    assert(!drains);
    br_render_no_pool=0;
    nx2_res_storage=1;
    force_tick(17);
    assert(drains==1 && force.applied==2160 && !br_render_fallback());
    force_tex[0]=(Texture){1,FT_TWIN,1,88};
    force.full=1;
    force_tick(17);
    assert(drains==2 && !force.applied && !force_tex[0].made && release_count==1 && unregistered==1);
    assert(nx2_res_force==2160 && br_render_fallback() && !force.full);
    for (unsigned i=0;i<7200;i++) {
        force.seen=720;
        force_tick(17);
        assert(!force.applied && !force.lock);
    }
    assert(drains==2 && release_count==1);
    force.seen=1080;
    for (unsigned i=0;i<30;i++) force_tick(17);
    assert(force.native==1080 && !force.applied && br_render_fallback());
    nx2_res_force=900;
    force_tick(17);
    assert(force.applied==900 && !br_render_fallback());
    force.full=1;
    nx2_res_force=540;
    force_tick(17);
    assert(force.applied==540 && !br_render_fallback());
    nx2_res_force=0;
    force_tick(17);
    assert(!force.applied && !br_render_fallback() && !res_waiting());
    puts("PASS pinned renderer, 2160p and 120 FPS selection, pool failure, ordered cleanup, no retries in 7200 frames, lower preset");
}
