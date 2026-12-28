"""Check the launch barrier and early framebuffer with the production helpers."""
from pathlib import Path
import subprocess, tempfile

repo = Path(__file__).resolve().parents[1]
browser = (repo/'src/browser.c').read_text()
start = browser[browser.index('int iz_browser('):]
assert start.index('painted=ordinary && startup_frame(') < start.index('start_probe(') < start.index('launcher_return_target()')
assert start.index('load_library_cache(&b)') < start.index('threadWaitForExit(&probe_thread)') < start.index('if (probe.owner)') < start.index('while (go && appletMainLoop())')
assert start.index('submit_frame(&frame)') < start.index('scan_begin(&b, &scan);',start.index('submit_frame(&frame)'))
assert 'iz_layered_log_support(' not in start
frame = browser[browser.index('static bool startup_frame('):browser.index('int iz_browser(')]
code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
typedef struct { bool usable; } LfsSupport;
typedef struct { void (*entry)(void *); void *ctx; } Thread;
static unsigned flags, calls, visited, closed, failure;
static const char foreign[]="foreign";
static uint64_t timer;
static uint64_t armGetSystemTick(void) {return timer++;}
static uint64_t armTicksToNs(uint64_t n) {return n;}
static void lfs_support(LfsSupport *s) { ++calls; s->usable=flags&1; }
static const char *lfs_external_recovery_notice(void) {return flags&2?foreign:NULL;}
static bool lfs_in_place(void) {return flags&(4|8);}
static bool iz_return_pending(void) {return flags&8;}
static bool lfs_language_pending(void) {return flags&16;}
static uint64_t iz_return_find(void) {++visited; return flags&32?777:0;}
#define R_SUCCEEDED(x) ((x)==0)
static int threadCreate(Thread *t,void (*fn)(void *),void *ctx,void *s,int n,int p,int cpu) {
    assert(!s&&n>0&&p>0&&cpu==-2); *t=(Thread){fn,ctx};return failure==1;
}
static int threadStart(Thread *t) {assert(t->ctx);return failure==2;}
static void threadClose(Thread *t) {assert(t->ctx);++closed;}
#include "startup_probe.inc"
#define WIDTH 4
#define IZ_NUP_TITLE "NX2 BreRun"
typedef unsigned u32;
typedef int Framebuffer;
typedef int Cover;
static unsigned begins,ends,copies,draws;
static uint32_t scratch[16],target[16],*pixels=scratch;
static unsigned char *framebufferBegin(Framebuffer *fb,u32 *stride) {
    begins++; *stride=*fb;return *fb?(unsigned char *)target:NULL;
}
static void framebufferEnd(Framebuffer *fb) {assert(*fb && pixels==scratch);ends++;}
static void draw_shortcut_title(const Cover *brand,const char *title,const char *stage) {
    assert(*brand && !strcmp(title,IZ_NUP_TITLE) && *stage);++draws;pixels[0]=99;
}
static void copy_frame(unsigned char *out,u32 stride,int w,int h,uint32_t *p,const uint16_t *map,const Cover *brand) {
    assert(stride==8 && w==2 && h==2 && map && !brand && p==scratch && *p==99);
    memcpy(out,p,4);++copies;
}
""" + frame + r"""
int main(void) {
    for(failure=0;failure<3;failure++) for(flags=0;flags<64;flags++) {
        calls=visited=closed=0;
        Thread thread={0};StartupProbe p={0};
        if(start_probe(&p,&thread)) {
            assert(!failure && !calls && !atomic_load(&p.checked_service));
            thread.entry(thread.ctx); threadClose(&thread);
        }
        assert(closed==(failure!=1) && calls==1 && atomic_load(&p.checked_service));
        bool marked=flags&2,usable=flags&1,pending=flags&(4|8);
        bool restore=!marked && ((usable&&pending) || (flags&8) || (flags&16));
        bool blocked=!marked && !usable && pending && !restore;
        bool search=!marked && usable && !restore;
        assert(p.owner==(marked?foreign:NULL) && p.restore==restore && p.blocked==blocked);
        assert(visited==search && p.donor==((search&&(flags&32))?777:0));
    }
    uint16_t map[2]={0,2};Cover icon=1;Framebuffer fb=16;
    assert(startup_frame(&fb,4,4,NULL,&icon,"Opening library") && *target==99 && !copies);
    *target=0;fb=8;
    assert(startup_frame(&fb,2,2,map,&icon,"Opening library") && *target==99 && copies==1);
    fb=0;
    assert(!startup_frame(&fb,2,2,map,&icon,"Opening library"));
    assert(begins==3 && ends==2 && draws==2 && pixels==scratch);
    puts("PASS 192 recovery and thread states, first present, compact fallback and unavailable buffer");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    test=Path(tmp)/'startup'
    subprocess.run(['cc','-std=gnu11','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-no-pie','-I',repo/'src','-x','c','-','-o',test],
                   input=code,text=True,check=True)
    subprocess.run([test],check=True)
