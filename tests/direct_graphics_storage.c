// SPDX-License-Identifier: MIT
// Exercise the real Direct storage adapter with a driver that only accepts
// the second request when it has its own live pages and the original flags.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint64_t u64;
typedef uint32_t u32;
typedef uint8_t u8;
typedef u64 (*Fn4)(u64,u64,u64,u64);
#include "spinlock.h"
static u8 backing[324*1024*1024];
static u8 *nx2_big_at = backing;
static u64 nx2_big_size = sizeof backing;
static u32 nx2_game_cfg_mb, nx2_game_room_mb=64;
u64 nx2_compat_block=2048ull<<20;
u64 nx2_heap_given_now(void) {return 6000ull<<20;}
static u64 nx2_game_room_end(void) { return (u64)nx2_big_at + (1u<<20); }
static int allocations, no_memory, missing_setter, rejected, retries;
static void *fps_device = backing;
static void *nx2_big_alloc(size_t bytes, int low) {
    assert(low && bytes < sizeof backing - 1);
    ++allocations;
    return no_memory ? NULL : backing + 1;
}
static unsigned frame_reports;
void nx2_log(const char *fmt, ...) { if (strstr(fmt,"first frame")) ++frame_reports; }
#include "switch1/direct_graphics_report.h"
typedef struct {void *device,*storage; size_t size; int flags;} Builder;
static Builder read_builder(const void *p) { Builder b; memcpy(&b,p,sizeof b); return b; }
static void *get_memory(const void *p) { return read_builder(p).storage; }
static void *get_device(const void *p) { return read_builder(p).device; }
static size_t get_size(const void *p) { return read_builder(p).size; }
static int get_flags(const void *p) { return read_builder(p).flags; }
static void defaults(void *p) { memset(p,0,sizeof(Builder)); }
static void set_device(void *p,void *d) { Builder b=read_builder(p); b.device=d; memcpy(p,&b,sizeof b); }
static void set_storage(void *p,void *s,size_t n) { Builder b=read_builder(p); b.storage=s; b.size=n; memcpy(p,&b,sizeof b); }
static void set_flags(void *p,int f) { Builder b=read_builder(p); b.flags=f; memcpy(p,&b,sizeof b); }
static void *real_get(void *dev, const char *name) {
    assert(dev==fps_device);
    if (!strcmp(name,"nvnMemoryPoolBuilderGetMemory")) return get_memory;
    if (!strcmp(name,"nvnMemoryPoolBuilderGetSize")) return get_size;
    if (!strcmp(name,"nvnMemoryPoolBuilderGetFlags")) return get_flags;
    if (!strcmp(name,"nvnMemoryPoolBuilderGetDevice")) return get_device;
    if (!strcmp(name,"nvnMemoryPoolBuilderSetDefaults")) return defaults;
    if (!strcmp(name,"nvnMemoryPoolBuilderSetDevice")) return set_device;
    if (!strcmp(name,"nvnMemoryPoolBuilderSetStorage")) return missing_setter ? NULL : set_storage;
    if (!strcmp(name,"nvnMemoryPoolBuilderSetFlags")) return set_flags;
    assert(0);
    return NULL;
}
static void *(*lookup)(void *,const char *)=real_get;
#define real_get lookup
#include "switch1/direct_graphics_storage.inc"

static u8 *pages[1024];
static size_t sizes[1024];
static u64 original_builder, original_result;
static int fault;
static u64 driver(u64 obj,u64 addr,u64 c,u64 d) {
    Builder b=read_builder((const void *)addr);
    if (addr==original_builder) {
        if (!(original_result&0xff) && fault!=1) {
            u32 kernel[2]={0,0}, service[2]={0x200f3,0x200f3}, reply[2]={0x75,0x75};
            if (fault==2) service[1]=0x123;
            if (fault==3) kernel[0]=1;
            if (fault==4) reply[0]=0x80;
            u64 first=(uintptr_t)b.storage, last=first+b.size-1;
            br_report_graphics_request(first,last-(fault==5),2,kernel,service,reply);
        }
        return original_result;
    }
    assert(obj && obj<1024 && addr%16==0 && b.device==fps_device && b.flags==0xa1);
    assert(((uintptr_t)b.storage&65535)==0 && c==b.size && !d);
    assert((u8 *)b.storage>=br_pools.storage && (u8 *)b.storage+b.size<=br_pools.storage+br_pools.pages*BR_POOL_ALIGNMENT);
    assert(!pages[obj]);
    for (unsigned i=1;i<1024;++i)
        if (pages[i]) assert((u8 *)b.storage+b.size<=pages[i] || pages[i]+sizes[i]<=(u8 *)b.storage);
    ++retries;
    if (rejected) return 0;
    pages[obj]=b.storage;
    sizes[obj]=b.size;
    pages[obj][0]=(u8)obj;
    pages[obj][b.size-1]=(u8)~obj;
    return 1;
}
static void release(u64 obj) {
    assert(pages[obj] && pages[obj][0]==(u8)obj && pages[obj][sizes[obj]-1]==(u8)~obj);
    br_end_pool(obj);
    pages[obj]=NULL;
}
static u64 attempt(u64 obj,Builder b,u64 first) {
    Builder before=b;
    original_builder=(u64)&b;
    original_result=first;
    u64 r=br_init_pool(driver,obj,(u64)&b,b.size,0);
    assert(before.device==b.device && before.size==b.size && before.storage==b.storage && before.flags==b.flags);
    return r;
}
int main(void) {
    char info[256];
    assert(!br_pool_sample(info,sizeof info,0,0));
    const u64 title=0x0100000000300000ull;
    Builder parent={fps_device,(void *)0x627ac01000ull,32u<<20,0x22};
    Builder screen={fps_device,(void *)0x627ac02000ull,19660800,0xa1};
    Builder second={fps_device,(void *)0x627bec3000ull,6602752,0xa1};
    br_prepare_graphics_storage(title,0);
    br_prepare_graphics_storage(0x0400000000300000ull,1);
    br_prepare_graphics_storage(0,1);
    assert(!allocations && !attempt(10,screen,0));
    nx2_big_size=33u<<20;
    assert(!br_prepare_graphics_storage(title,1) && !allocations);
    nx2_big_size=sizeof backing;
    no_memory=1; assert(!br_prepare_graphics_storage(title,1));
    assert(!attempt(10,screen,0) && !br_pools.storage);
    no_memory=0; assert(br_prepare_graphics_storage(title,1)==BR_POOL_BYTES);
    assert(allocations==2 && !attempt(10,screen,0));
    assert(attempt(7,parent,1)==1);
    assert(attempt(10,screen,1)==1); br_end_pool(10);
    // A previous refusal of exactly these pages must not authorize another call.
    br_note_graphics_refusal((uintptr_t)screen.storage,(uintptr_t)screen.storage+screen.size-1);
    for (fault=1;fault<=5;++fault) assert(attempt(10,screen,0x100)==0x100);
    fault=0;
    fps_device=backing+1;
    Builder foreign=screen; foreign.device=fps_device;
    assert(!attempt(10,foreign,0));
    fps_device=backing;
    assert(!br_pools.initialized && !retries);
    Builder other=screen;
    other.flags=0xa2; assert(!attempt(10,other,0)); // CPU-accessible
    other=screen; other.storage=(void *)((uintptr_t)parent.storage+(24u<<20)); assert(!attempt(10,other,0)); // only partial overlap
    other=screen; other.storage=(void *)(UINTPTR_MAX-4095); assert(!attempt(10,other,0));
    other=screen; other.size=BR_POOL_BYTES+4096; assert(!attempt(10,other,0));
    other=screen; other.device=NULL; assert(!attempt(10,other,0));
    missing_setter=1; assert(!attempt(10,screen,0)); missing_setter=0;
    br_end_pool(7); assert(!attempt(10,screen,0)); // retired range
    assert(!retries && !br_pools.active);
    assert(attempt(7,parent,1));
    rejected=1; assert(attempt(10,screen,0x100)==0x100 && !br_pools.active);
    rejected=0; assert(attempt(10,screen,0)==1);
    // Both failed requests in the console log, with the first pool still live.
    assert(attempt(11,second,0)==1 && retries==3);
    assert(!attempt(11,second,0) && retries==3);
    assert(!attempt(7,screen,0));
    u8 *first=pages[10];
    unsigned both=br_pools.active;
    assert(both==401 && br_pools.peak==both && br_pools.biggest==300);
    assert(!br_pool_sample(info,12,1,0));
    assert(br_pool_sample(info,sizeof info,1,0) && strstr(info,"peak=401 largest request=300"));
    assert(strstr(info,"largest free=4718") && strstr(info,"rejected=1"));
    assert(!br_pool_sample(info,sizeof info,10000,0));
    rejected=1; assert(!attempt(12,screen,0) && br_pools.active==both);
    rejected=0;
    release(10);
    assert(attempt(12,screen,0) && pages[12]==first);
    br_end_pool(7); // child leases outlive the parent
    assert(!attempt(13,second,0));
    release(11); release(12);
    assert(!br_pools.active);
    // Fragment the full reserve, ensure no overwrites on exhaustion, then
    // release adjacent runs and fulfill a larger request from the gap.
    assert(attempt(7,parent,1));
    Builder tiny=screen; tiny.size=1024u*1024;
    unsigned count=0;
    while (count<512 && attempt(20+count,tiny,0)) ++count;
    assert(count==319);
    for (unsigned i=0;i<count;i+=2) release(20+i);
    assert(!attempt(600,second,0));
    nx2_spin_lock(&br_pools.lock);
    assert(!br_pool_sample(info,sizeof info,2,1));
    nx2_spin_unlock(&br_pools.lock);
    assert(!br_pool_sample(info,sizeof info,2,0));
    assert(br_pool_sample(info,sizeof info,5001,0));
    assert(strstr(info,"active=2544/5119 peak=5104") && strstr(info,"largest free=31"));
    assert(strstr(info,"no space=2 rejected=2"));
    for (unsigned i=1;i<20;i+=2) release(20+i);
    assert(attempt(601,screen,0));
    release(601);
    for (unsigned i=21;i<count;i+=2) release(20+i);
    assert(!br_pools.active && attempt(10,screen,0) && attempt(11,second,0));
    assert(!frame_reports);
    br_render_presented(); br_render_presented();
    assert(frame_reports==1);
    release(10); release(11); br_end_pool(7);
    assert(br_pool_sample(info,sizeof info,5002,1));
    assert(strstr(info,"active=0/5119 peak=5104") && strstr(info,"largest free=5119"));
    assert(!br_pool_sample(info,sizeof info,5003,1));
    memset(&br_pools,0,sizeof br_pools);
    nx2_big_size=36u<<20;
    assert(br_prepare_graphics_storage(0x01007300020FA000ull,1)==(32u<<20));
    assert(attempt(7,parent,1) && attempt(10,screen,0) && attempt(11,second,0));
    assert(!attempt(12,screen,0));
    release(11); release(10); br_end_pool(7);
    memset(&br_pools,0,sizeof br_pools);
    nx2_big_size=sizeof backing;
    nx2_game_cfg_mb=4100;
    assert(!br_prepare_graphics_storage(title,1));
    nx2_game_cfg_mb=3900;
    assert(br_prepare_graphics_storage(0x0100000000500000ull,1)==116ull<<20);
    assert(attempt(7,parent,1) && attempt(10,screen,0));
    release(10); br_end_pool(7);
    puts("Direct graphics: multiple Switch 1 titles, refusal code, range, device, memory budgets and pool reuse passed.");
}
