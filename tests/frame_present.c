#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "cover.h"

typedef uint32_t u32;
typedef int Result;
#define R_SUCCEEDED(c) ((c)==0)
#define R_FAILED(c) ((c)!=0)
enum { WIDTH=8, HEIGHT=6, BRAND_X=0, BRAND_Y=0 };

typedef struct { pthread_t tid; void (*fn)(void*); void *arg; } Thread;
typedef struct { pthread_mutex_t lock; pthread_cond_t cv; bool set; atomic_int timed_waits, timeouts; } UEvent;
static bool fail_create, fail_start;
static void *launch(void *arg) { Thread *t=arg; t->fn(t->arg); return NULL; }
static Result threadCreate(Thread *t,void (*fn)(void*),void *arg,void *s,unsigned size,int prio,int core) {
    (void)s; (void)size; (void)prio; (void)core; t->fn=fn; t->arg=arg; return fail_create;
}
static Result threadStart(Thread *t) { return fail_start ? 1 : pthread_create(&t->tid,NULL,launch,t); }
static void threadWaitForExit(Thread *t) { assert(!pthread_join(t->tid,NULL)); }
static void threadClose(Thread *t) { (void)t; }
static void ueventCreate(UEvent *e,bool autoclear) {
    assert(autoclear); pthread_mutex_init(&e->lock,NULL); pthread_cond_init(&e->cv,NULL); e->set=false;
}
static void ueventSignal(UEvent *e) {
    pthread_mutex_lock(&e->lock); e->set=true; pthread_cond_signal(&e->cv); pthread_mutex_unlock(&e->lock);
}
static void ueventClear(UEvent *e) {
    pthread_mutex_lock(&e->lock); e->set=false; pthread_mutex_unlock(&e->lock);
}
#define waiterForUEvent(e) (e)
static void waitSingle(UEvent *e,uint64_t timeout) {
    pthread_mutex_lock(&e->lock);
    if (timeout == UINT64_MAX) {
        while (!e->set) pthread_cond_wait(&e->cv,&e->lock);
    } else {
        struct timespec deadline;
        clock_gettime(CLOCK_REALTIME,&deadline);
        deadline.tv_sec += timeout / 1000000000;
        deadline.tv_nsec += timeout % 1000000000;
        if (deadline.tv_nsec >= 1000000000) { ++deadline.tv_sec; deadline.tv_nsec -= 1000000000; }
        ++e->timed_waits;
        while (!e->set) {
            const int rc = pthread_cond_timedwait(&e->cv,&e->lock,&deadline);
            if (rc == ETIMEDOUT) { ++e->timeouts; break; }
            assert(rc == 0);
        }
    }
    e->set=false; pthread_mutex_unlock(&e->lock);
}
static unsigned poll_sleeps;
static void svcSleepThread(uint64_t ns) {
    assert(ns > 0);
    ++poll_sleeps;
}
static uint64_t armGetSystemTick(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
#define armTicksToNs(t) (t)
static void delay_ms(int ms) { struct timespec t={0,ms*1000000}; nanosleep(&t,NULL); }
static void wait_count(atomic_int *n,int value) {
    for (unsigned i=0;i<1000 && atomic_load(n)<value;++i) delay_ms(1);
    assert(atomic_load(n)>=value);
}

typedef struct {
    atomic_int begins, ends, completed;
    atomic_bool hold_begin, hold_end, fail_once;
    uint32_t data[HEIGHT*(WIDTH+4)], shown[8];
    u32 stride; bool owned;
} Framebuffer;
static unsigned char *framebufferBegin(Framebuffer *fb,u32 *stride) {
    if (atomic_exchange(&fb->fail_once,false)) return NULL;
    assert(!fb->owned); fb->owned=true; ++fb->begins;
    while (atomic_load(&fb->hold_begin)) delay_ms(1);
    *stride=fb->stride; return (unsigned char*)fb->data;
}
static void framebufferEnd(Framebuffer *fb) {
    assert(fb->owned);
    unsigned frame=atomic_fetch_add(&fb->ends,1);
    uint32_t image=fb->data[0];
    while (atomic_load(&fb->hold_end)) delay_ms(1);
    assert(image==fb->data[0] && frame<8);
    fb->shown[frame]=image; fb->owned=false; ++fb->completed;
}
static bool iz_app_data_path(const char *self,const char *name,char *out,size_t cap) {
    (void)self; (void)name; (void)out; (void)cap; return false;
}
#define IZ_NUP_VERSION "fixture"
#include "library_performance.h"
#include "frame_copy.h"
#include "frame_present.inc"

static void available(FramePresenter *f) {
    for (unsigned i=0;i<1000;++i) { if (frame_available(f)) return; delay_ms(1); }
    assert(false);
}
static void draw_id(FramePresenter *f,uint32_t id) {
    uint32_t *p=frame_direct(f)?(uint32_t*)f->output:f->scratch;
    for (unsigned i=0;i<WIDTH*HEIGHT;++i) p[i]=id;
    submit_frame(f);
}
static void background(int width,int height,u32 stride) {
    Framebuffer fb={.hold_begin=true,.hold_end=true,.stride=stride};
    uint16_t screen_x[WIDTH]; for(int i=0;i<width;i++)screen_x[i]=i*WIDTH/width;
    uint32_t scratch[WIDTH*HEIGHT]={0}; Cover brand={0}; IzNavigationTimes t={0};
    FramePresenter f={.fb=&fb,.width=width,.height=height,.scratch=scratch,.screen_x=screen_x,.brand=&brand,.times=&t};
    start_presenter(&f); wait_count(&fb.begins,1);
    uint32_t selection=0;
    for(unsigned i=0;i<2000;++i) { ++selection; assert(!frame_available(&f)); }
    uint64_t key=armGetSystemTick(); atomic_store(&fb.hold_begin,false); available(&f);
    f.input=key; f.drawing=armGetSystemTick(); f.drawn=f.drawing;
    draw_id(&f,selection); wait_count(&fb.ends,1);
    for(unsigned i=0;i<3000;++i) { ++selection; assert(!frame_available(&f)); }
    assert(fb.begins==1 && fb.completed==0);
    delay_ms(12); atomic_store(&fb.hold_end,false); available(&f);
    assert(t.key_to_present.count==1 && t.key_to_present.max_us>=10000 && t.present.max_us>=10000);
    draw_id(&f,selection); wait_count(&fb.completed,2); available(&f);
    stop_presenter(&f); // Pair an acquired, unused buffer before close.
    assert(fb.begins==fb.ends && fb.ends==fb.completed && !fb.owned);
    assert(fb.shown[0]==2000 && fb.shown[1]==5000 && fb.shown[2]==5000);
}
static void sync_fallback(int mode) {
    Framebuffer fb={.stride=WIDTH*4};
    FramePresenter f={.fb=&fb,.width=WIDTH,.height=HEIGHT};
    fail_create=mode==0; fail_start=mode==1; atomic_store(&fb.fail_once,mode==2);
    start_presenter(&f); available(&f);
    assert(atomic_load(&f.state)==FRAME_SYNC);
    draw_id(&f,431); stop_presenter(&f); assert(fb.begins==1 && fb.ends==1 && fb.shown[0]==431);
}
static void *release_blocks(void *arg) {
    Framebuffer *fb=arg; delay_ms(10); atomic_store(&fb->hold_end,false); atomic_store(&fb->hold_begin,false); return NULL;
}
static void *release_during_wait(void *arg) {
    FramePresenter *frame = arg;
    wait_count(&frame->buffer_ready.timed_waits,2);
    atomic_store(&frame->fb->hold_begin,false);
    return NULL;
}

static void pending_repaint(void) {
    Framebuffer fb={.hold_begin=true,.stride=WIDTH*4};
    FramePresenter f={.fb=&fb,.width=WIDTH,.height=HEIGHT};
    start_presenter(&f);
    wait_count(&fb.begins,1);
    ueventSignal(&f.buffer_ready); // A last-frame notification must not keep input polling busy.
    wait_for_next_poll(&f,true,4000000);
    assert(f.buffer_ready.timeouts==1 && !frame_available(&f) && poll_sleeps==0);
    pthread_t release;
    assert(!pthread_create(&release,NULL,release_during_wait,&f));
    wait_for_next_poll(&f,true,1000000000);
    assert(!pthread_join(release,NULL));
    assert(f.buffer_ready.timeouts==1 && frame_available(&f));
    wait_for_next_poll(&f,true,4000000);
    assert(f.buffer_ready.timed_waits==2 && poll_sleeps==0);
    wait_for_next_poll(&f,false,8000000);
    assert(poll_sleeps==1);
    stop_presenter(&f);
}
static void exit_while_blocked(bool during_end) {
    Framebuffer fb={.stride=WIDTH*4};
    FramePresenter f={.fb=&fb,.width=WIDTH,.height=HEIGHT};
    atomic_store(&fb.hold_begin,!during_end); atomic_store(&fb.hold_end,during_end);
    start_presenter(&f); wait_count(&fb.begins,1);
    if (during_end) { available(&f); draw_id(&f,118); wait_count(&fb.ends,1); }
    pthread_t unstick; assert(!pthread_create(&unstick,NULL,release_blocks,&fb));
    stop_presenter(&f); assert(!pthread_join(unstick,NULL));
    assert(fb.begins==1 && fb.ends==1 && fb.completed==1 && !fb.owned);
    if (during_end) assert(fb.shown[0]==118);
}
int main(void) {
    pending_repaint();
    background(WIDTH,HEIGHT,WIDTH*4); background(WIDTH,HEIGHT,(WIDTH+4)*4); background(4,3,7*4);
    exit_while_blocked(false); exit_while_blocked(true);
    for (int i=0;i<3;i++) sync_fallback(i);
    IzNavigationTimes empty={0}; iz_navigation_report(&empty,"unused");
    puts("Pending repaints woke on a buffer grant, sustained stalls returned on the input timeout, stale grants and idle waits passed. 5,000 input changes, latest-only output, paired exit and sync fallbacks passed.");
}
