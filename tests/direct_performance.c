#include "direct_performance.h"
#include "direct_render.h"
#include <assert.h>
#include <stdio.h>
typedef unsigned Result;
typedef uint64_t u64;
enum { ApmCpuBoostMode_Normal, ApmCpuBoostMode_FastLoad };
#define R_FAILED(x) ((x)!=0)
#define nx2_log(...) ((void)0)
static bool iz_direct_boost, requested, refused, reset_error, cancel_error;
static unsigned calls, errors;
static int result;
static int nx2_load(void) {
    ++calls;
    assert(requested==(iz_direct_boost && !refused));
    return result;
}
static Result appletSetCpuBoostMode(int mode) {
    if (mode==ApmCpuBoostMode_FastLoad && refused) return 1;
    if (mode==ApmCpuBoostMode_Normal && reset_error) return 2;
    requested=mode==ApmCpuBoostMode_FastLoad;
    return 0;
}
static Result appletCancelCpuBoostMode(void) {
    if (cancel_error) return 3;
    requested=false;
    return 0;
}
static void nx2_crash(const char *msg) {assert(msg); ++errors;}
#include "direct_boost.inc"
int main(void) {
    BrPerformance p={0};
    assert(!br_decode_performance("012", &p));
    assert(!br_decode_performance("91000000",&p));
    assert(br_decode_performance("21221214",&p));
    assert(!strcmp(br_engine_preference(p,"framerate"),"unlocked"));
    assert(!strcmp(br_engine_preference(p,"refresh"),"120"));
    assert(!br_decode_performance("31221214",&p));
    assert(!br_decode_performance("212212143",&p));
    assert(br_decode_performance("312212141",&p));
    assert(!strcmp(br_engine_preference(p,"framerate"),"40"));
    assert(!strcmp(br_engine_preference(p,"refresh"),"60"));
    assert(br_choices(BR_PACING,false)==2);
    assert(!strcmp(br_engine_preference(p,"compat_memory"),"3584"));
    assert(!br_engine_preference(p,"save"));
    assert(br_decode_performance("0000000004",&p) && br_needs_overlay(p));
    assert(!strcmp(br_engine_preference(p,"resolution"),"720"));
    const char *heights[]={"","360","480","540","720","900","1080","1440","2160"};
    assert(br_choices(BR_RENDER,true)==9);
    for (unsigned i=0;i<9;i++) {
        char saved[]="00000000000";
        saved[BR_RENDER]='0'+i;
        assert(br_decode_performance(saved,&p));
        assert(!strcmp(br_engine_preference(p,"resolution"),heights[i]));
        assert(br_needs_overlay(p)==(i!=0));
    }
    assert(!br_decode_performance("0000000009",&p));
    assert(!br_decode_performance("000000000:",&p));
    assert(br_render_offset(0,4096,4096,4096)==0);
    assert(br_render_offset(512,4096,4096,8192)==4096);
    assert(br_render_offset(513,4097,4096,8192)==UINT64_MAX);
    assert(br_render_offset(4096,UINT64_MAX,4096,256u<<20)==UINT64_MAX);
    assert(br_render_offset(UINT64_MAX-8,20,4096,UINT64_MAX)==UINT64_MAX);
    assert(br_render_offset(0,128,4097,256u<<20)==UINT64_MAX);
    assert(br_render_offset(1,1,0,4096)==UINT64_MAX);
    assert(br_render_layout_ok(14,16) && br_render_layout_ok(0,0));
    assert(!br_render_layout_ok(32,2) && !br_render_layout_ok(-1,4));
    assert(!br_render_layout_ok(1,17) && !br_render_layout_ok(1,3));
    for (unsigned mib=128;mib<=256;mib+=64) {
        uint64_t cap=(uint64_t)mib<<20;
        for (uint64_t align=4096;align<=65536;align*=2) {
            for (uint64_t pos=0;pos<=cap+1;pos+=100003) {
                uint64_t size=(pos%16384)*109;
                uint64_t at=br_render_offset(pos,size,align,cap);
                uint64_t rounded=(pos+align-1)&~(align-1);
                assert(at==((size && rounded+size<=cap) ? rounded : UINT64_MAX));
            }
        }
    }
    puts("PASS all render presets, pool limits, padding and invalid driver layouts");
    assert(br_decode_performance("000000000",&p) && !br_needs_overlay(p));
    assert(br_decode_performance("00000000002",&p) && br_needs_overlay(p));
    assert(!strcmp(br_engine_preference(p,"forcefps"),"90"));
    assert(!br_decode_performance("00000000004",&p));
    assert(!br_load_program() && !requested && calls==1);
    iz_direct_boost=true;
    assert(!br_load_program() && !requested && calls==2);
    result=5;
    assert(br_load_program()==5 && !requested);
    refused=true;
    assert(br_load_program()==5 && !requested);
    refused=false;reset_error=true;result=0;
    assert(!br_load_program() && !requested && !errors);
    cancel_error=true;
    assert(br_load_program()==1 && errors==1);
    puts("Performance profile validation and normal, refused and failed boost restoration passed.");
}
