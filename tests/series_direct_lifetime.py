"""Run BreRun's generated worker teardown and fallback audio with host threads."""
from pathlib import Path
import subprocess
import sys
import tempfile

root=Path(__file__).resolve().parents[1]
builder=root/'tools/build_game_engine.py'

def section(text,start,end):
    offset=text.index(start)
    return text[offset:text.index(end,offset)]

with tempfile.TemporaryDirectory() as work:
    directory=Path(work)
    sys.argv=[str(builder),work,'test']
    sys.path.insert(0,str(builder.parent))
    source=builder.read_text().split('subprocess.run([sys.executable,builder,')[0]
    exec(compile(source,str(builder),'exec'),{'__file__':str(builder)})
    runtime=directory/'direct/loader/runtime'
    main,game,audio,watch,log=[(runtime/(n+'.c')).read_text() for n in ('main','game','audio2','nvnwatch','log')]
    assert log.index('const int panel=br_stop_panel()')<log.index('__atomic_store_n(&written, 1,')
    assert log.index('br_stop_unpacker();')<log.index('__atomic_store_n(&written, 1,')
    assert 'if (!br_submit_read(&asked_state))' in game
    assert 'br_consume_read(&asked_state)' in game
    assert 'sw[ROW_HHBOOST] = nx2_hhboost != 0;' in watch
    toggle=section(watch,'else if (row == ROW_HHBOOST) ','else if (row == ROW_CORES)').split(') ',1)[1]
    logic=r'''
#include <pthread.h>
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdio.h>
typedef unsigned int u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef uint16_t u16;
typedef uint8_t u8;
typedef int Result;
typedef struct { pthread_t id; void (*entry)(void*); int active; } Thread;
static int joined,closed,fail;
#define R_FAILED(x) ((x)!=0)
#define R_SUCCEEDED(x) ((x)==0)
#define waiterForThread(t) (t)
static int waitSingle(Thread *t,u64 timeout){assert(timeout==100000000 && t->active); return fail==3;}
static int threadWaitForExit(Thread *t){
    assert(t->active);
    if(fail==4)return -1;
    assert(!pthread_join(t->id,NULL)); t->active=0; ++joined; return 0;
}
static int threadClose(Thread *t){assert(!t->active); ++closed;return 0;}
static int threadCreate(Thread *t,void (*entry)(void*),void *arg,void *mem,size_t size,int priority,int core){
    assert(!arg && !mem && size>0 && priority==0x3B && core==3);
    t->entry=entry;return fail==1;
}
static void *launch(void *thread){Thread *t=thread;t->entry(NULL);return NULL;}
static int threadStart(Thread *t){
    if(fail==2)return -1;
    t->active=1;return pthread_create(&t->id,NULL,launch,t);
}
static void svcSleepThread(u64 ns){usleep(ns/1000);}
static int menu_open;
static void hud_touch(void){}
static void ram_look(void){}
static void nx2_overlay_tick(void){}
static int tr_wanted(void){return 1;}
static void blend_step(void){}
static struct { int pub; } tr;
static Thread unpacker;
static int unpacker_up;
static volatile u32 asked_rom,asked_file,asked_state,asked_rc;
static unsigned inside,allow;
static void unpack_one(u32 rom,u32 file){
    assert(rom==7 && file==11);
    __atomic_store_n(&inside,1,__ATOMIC_RELEASE);
    while(!__atomic_load_n(&allow,__ATOMIC_ACQUIRE)) usleep(100);
    asked_rc=17;
}
static uint64_t armGetSystemTick(void){return 100;}
static uint64_t armGetSystemTickFreq(void){return 19200000;}
static void nx2_spin_lock(u32 *l){assert(!*l);*l=1;}
static void nx2_spin_unlock(u32 *l){assert(*l);*l=0;}
static void *nx2_symbol(const char *s){(void)s;return NULL;}
static void nx2_log(const char *s,...){(void)s;}
typedef int Service;
static int services;
static int serviceIsActive(Service *s){return *s;}
static void serviceClose(Service *s){assert(*s);++services;*s=0;}
static int docked(int nx2_hhboost,int pressed) {
    enum {A=1, LEFT=2}; int back=(pressed & LEFT)!=0;
''' + toggle + r'''
    return nx2_hhboost;
}
''' + section(watch,'#include "direct_workers.h"','static void blend_main(void *arg);') + \
    section(watch,'static void blend_main(void *arg) {','// The panel on a picture larger') + \
    section(game,'int br_stop_unpacker(void)', 'void br_start_unpacker(void)') + \
    section(audio,'typedef struct Buffer {','static void *silent_out') + \
    section(main,'static Service audio, renderer;', 'static void br_finish_startup(') + r'''
int main(void){
    for(int state=0;state<=1;state++){
        assert(docked(state,1)==!state && docked(state,2)==0 && docked(state,4)==1);
    }
    for(fail=1;fail<=2;fail++){
        assert(br_start_panel(&br_meter_thread,&br_meter_live,meters_main,0x10000,3));
        assert(!br_meter_live && closed==fail-1);
    }
    fail=0;
    assert(!br_start_panel(&br_meter_thread,&br_meter_live,meters_main,0x10000,3));
    assert(!br_start_panel(&br_blend_thread,&br_blend_live,blend_main,0x8000,3));
    fail=3;assert(!br_stop_panel() && joined==0 && closed==1);
    fail=4;assert(!br_stop_panel() && joined==0 && closed==1);
    fail=0;assert(br_stop_panel() && br_stop_panel() && closed==3 && joined==2);
    // Pause a read inside the decompressor. Teardown must not discard the answer.
    asked_rom=7;asked_file=11;unpacker.entry=unpacker_main;
    assert(!threadStart(&unpacker));unpacker_up=1;
    assert(br_submit_read(&asked_state));
    while(!__atomic_load_n(&inside,__ATOMIC_ACQUIRE)) usleep(100);
    fail=3;assert(!br_stop_unpacker() && closed==3);
    __atomic_store_n(&allow,1,__ATOMIC_RELEASE);
    fail=0;assert(br_stop_unpacker() && br_stop_unpacker() && closed==4 && joined==3);
    assert(asked_state==(BR_STOP|BR_RESULT) && asked_rc==17);
    br_consume_read(&asked_state);assert(asked_state==BR_STOP && !br_submit_read(&asked_state));
    for(unsigned phase=0;phase<=3;phase++){
        volatile u32 state=BR_IDLE;
        if(!phase){br_stop_reads(&state);assert(!br_submit_read(&state));continue;}
        assert(br_submit_read(&state));
        if(phase==1) br_stop_reads(&state);
        br_finish_read(&state);
        if(phase==2) br_stop_reads(&state);
        br_consume_read(&state);
        if(phase==3) br_stop_reads(&state);
        assert(!br_submit_read(&state));
    }
    // A close must not dereference an already returned or destroyed buffer.
    int first,second;
    u32 config[]={44100,6};
    assert(!open_default(&first,config) && sample_rate(&first)==44100 && channel_count(&first)==6);
    Buffer *b=calloc(1,sizeof *b);
    assert(!start_out(&first) && !out_state(&first) && append(&first,b));
    stop_out(&first);assert(out_state(&first));
    free(b);
    close_out(&first);close_out(&first);
    assert(!out.first && !out.last && !out.end && !out.owner && !released(&first));
    assert(!open_default_event(&second,NULL,NULL) && sample_rate(&second)==48000 && channel_count(&second)==2);
    Buffer fresh={0};
    assert(!append(&first,&fresh) && append(&second,&fresh));
    close_out(&first);
    assert(released(&second)==&fresh);
    close_out(&second);
    audio=nx2_audio_master=1; renderer=nx2_audren_master=2;
    br_close_startup_audio();br_close_startup_audio();
    assert(services==2 && !nx2_audio_master && !nx2_audren_master);
    puts("PASS panel stop, delayed read, timeout/retry, audio reopen, stale owner, startup cleanup, Docked speeds");
}
'''
    code=directory/'test.c'
    code.write_text(logic)
    exe=directory/'test'
    subprocess.run(['cc','-std=gnu11','-O1','-Wall','-Werror','-Wno-unused-function','-no-pie',
                    '-pthread','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(runtime),
                    code,'-o',exe],check=True)
    subprocess.run([exe],check=True,timeout=10)
