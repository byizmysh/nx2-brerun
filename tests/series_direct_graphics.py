"""Exercise the adapted runtime's error reporting without a GPU or console modules."""
from pathlib import Path
import subprocess
import sys
import tempfile

repo = Path(__file__).resolve().parents[1]
builder = repo/'tools/build_game_engine.py'
source = builder.read_text().split('subprocess.run([sys.executable,builder,')[0]
with tempfile.TemporaryDirectory() as tmp:
    old = sys.argv
    sys.argv = [str(builder), tmp, 'test']
    # exec() does not add the builder directory like python tools/build_game_engine.py does.
    sys.path.insert(0, str(builder.parent))
    try:
        exec(compile(source, str(builder), 'exec'), {'__file__': str(builder)})
    finally:
        sys.path.pop(0)
        sys.argv = old
    runtime = Path(tmp)/'direct/loader/runtime'
    svc = (runtime/'svc.c').read_text()
    handling = svc[svc.index('    if (gpu_103 &&'):svc.index('    static u32 gpu_events[64];')]
    code = r'''
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "switch1/direct_graphics_report.h"
typedef uint64_t u64;
typedef uint32_t u32;
typedef unsigned char u8;
static int report_count, pool_reports, missing, lookups, mode, calls;
static unsigned refusals;
void br_note_graphics_refusal(u64 first,u64 last) {
    assert(first==0x12345000 && last==0x12346fff);
    ++refusals;
}
static bool omit_getters;
static u8 packet[64];
static u32 rd32(const void *p){u32 n;memcpy(&n,p,4);return n;}
static u64 rd64(const void *p){u64 n;memcpy(&n,p,8);return n;}
static void put32(void *p,u32 n){memcpy(p,&n,4);}
void nx2_log(const char *fmt,...) {
    va_list ap;va_start(ap,fmt);
    if(strstr(fmt,"request: range")) {
        assert(va_arg(ap,u64)==0x12345000 && va_arg(ap,u64)==0x12346fff);
        assert(va_arg(ap,u64)==2);++report_count;
    } else if(strstr(fmt,"GPU memory attempt")) {
        assert(va_arg(ap,u64)==(mode==3 ? 0x111u : 0u));
        assert(va_arg(ap,u64)==(mode==3 || mode==4 ? 0u : 0x456u));
        assert(va_arg(ap,u64)==(mode==3 ? 0u : mode==4 ? 0x80u : 0x75u));
    } else if(strstr(fmt,"requested bytes")) {
        assert(va_arg(ap,u64)==((1ull<<32)+4096));++pool_reports;
    } else if(strstr(fmt,"failed pool: flags")) {
        assert(va_arg(ap,u64)==0x29);
    } else if(strstr(fmt,"storage present")) {
        assert(va_arg(ap,u64)==1 && va_arg(ap,u64)==0);
    } else if(strstr(fmt,"getters unavailable")) ++missing;
    va_end(ap);
}
typedef struct {u64 type,attr,perm,addr,size;} MemoryInfo;
enum {CUR_PROCESS_HANDLE=0};
static int svcGetInfo(u64 *out,int a,int b,int c){(void)a;(void)b;(void)c;*out=0;return 0;}
static int svcQueryMemory(MemoryInfo *mi,u32 *pi,u64 at){(void)mi;(void)pi;(void)at;return 0;}
static u32 svcSendSyncRequest(u32 h) {
    assert(h==7 && rd32(packet)==0x75 && rd32(packet+0x18)==0);
    assert(rd32(packet+0x1c)==(calls ? 0u : 2u));
    ++calls;
    if(mode==3) return 0x111;
    put32(packet+8,mode==5 ? 0x200f3 : mode==2 || (mode==1 && calls==1) ? 0x456 : 0);
    put32(packet+12,0x42);
    if(mode==4)put32(packet,0x80);
    return 0;
}
static void handle(u8 *m,u8 *gpu_asked) {
    const int gpu_103=1;
    const u32 rc=0,h=7;
    u32 br_kernel[2]={0},br_service[2]={0},br_reply[2]={0};
''' + handling + r'''
}
static void attempt(int choice) {
    mode=choice;calls=0;
    u8 asked[32]={0},saved[16];
    put32(asked,0x77);put32(asked+4,6);put32(asked+8,0x12345000);
    put32(asked+16,0x12346fff);asked[0x18]=2;
    memcpy(packet,asked,32);put32(packet+8,0x2f3);memcpy(saved,packet,16);
    handle(packet,asked);
    assert(calls==(mode==0 ? 1 : 2));
    if(mode<2) assert(rd32(packet)==0x77 && rd32(packet+8)==0 && rd32(packet+12)==0x42);
    else assert(!memcmp(packet,saved,16));
}
static size_t pool_size(const void *builder){assert(builder==packet);return (1ull<<32)+4096;}
static int pool_flags(const void *builder){assert(builder==packet);return 0x29;}
static const void *pool_memory(const void *builder){assert(builder==packet);return (void *)0x12345000;}
static void *get(void *device,const char *name) {
    assert(device==packet);++lookups;
    if(omit_getters)return NULL;
    if(!strcmp(name,"nvnMemoryPoolBuilderGetSize"))return (void *)pool_size;
    if(!strcmp(name,"nvnMemoryPoolBuilderGetFlags"))return (void *)pool_flags;
    assert(!strcmp(name,"nvnMemoryPoolBuilderGetMemory"));return (void *)pool_memory;
}
int main(void) {
    for(int i=0;i<12;++i)attempt(0); // Exceed the upstream startup trace limit.
    attempt(1);assert(!report_count); // First refusal, second attempt succeeds.
    attempt(2);attempt(3);attempt(4);assert(report_count==3);
    for(int i=0;i<10;++i)attempt(2);
    assert(report_count==4); // Failures remain bounded independently of successes.
    assert(!refusals);
    attempt(5);assert(refusals==1 && report_count==4);
    br_report_graphics_pool(get,packet,packet);
    omit_getters=true;br_report_graphics_pool(get,packet,packet);
    br_report_graphics_pool(NULL,NULL,NULL);
    br_report_graphics_pool(get,packet,packet);
    assert(pool_reports==1 && missing==2 && lookups==6);
    puts("Direct graphics: late failures, both error domains, unchanged results, optional getters and log limits passed.");
}
'''
    exe = Path(tmp)/'graphics'
    subprocess.run(['cc','-x','c','-Wall','-Wextra','-Werror','-Isrc','-fsanitize=address,undefined',
                    '-','-o',exe],cwd=repo,input=code,text=True,check=True)
    subprocess.run([exe],check=True)
    subprocess.run(['cc','-Wall','-Wextra','-Werror','-Isrc','-I'+str(runtime),
                    '-fsanitize=address,undefined','tests/direct_graphics_storage.c','-o',exe],
                   cwd=repo,check=True)
    subprocess.run([exe],check=True)

with tempfile.TemporaryDirectory() as work:
    exe = Path(work)/'graphics-stats'
    subprocess.run(['cc','-std=gnu17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-no-pie','-Isrc','tests/direct_graphics_stats.c','-o',exe],
                   cwd=repo,check=True)
    subprocess.run([exe],cwd=work,check=True)
