"""Block real cover scheduling on a fixture read while navigating and invalidating the catalog."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
browser = (root / "src/browser.c").read_text()
worker = (root / "src/cover_worker.inc").read_text()
def extract(start, end):
    return browser[browser.index(start):browser.index(end, browser.index(start))]

worker_type = extract("typedef struct {\n    Thread thread;\n    UEvent wake;", "typedef struct {\n    Thread thread;\n    atomic_bool done, basics_ready")
cover_type = extract("typedef struct {\n    char name[512];\n    uint64_t key;", "typedef struct {\n    IzGameCardDetails card_details;")
preamble = r'''
#define _POSIX_C_SOURCE 200809L
#include "library_cache.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef IzLibraryEntry Entry;
typedef struct { pthread_t tid; void (*fn)(void *); void *ctx; } Thread;
typedef struct { pthread_mutex_t lock; pthread_cond_t cv; bool set; } UEvent;
typedef int Result;
#define R_SUCCEEDED(c) ((c)==0)
#define R_FAILED(c) ((c)!=0)
static int creates, closes, fail_create;
static void *entrypoint(void *p) { Thread *t=p; t->fn(t->ctx); return NULL; }
static Result threadCreate(Thread *t, void (*fn)(void *), void *ctx, void *s, int n, int prio, int core) {
    (void)s; (void)n; (void)prio; (void)core; ++creates;
    t->fn=fn; t->ctx=ctx; return fail_create;
}
static Result threadStart(Thread *t) { return pthread_create(&t->tid,NULL,entrypoint,t); }
static void threadWaitForExit(Thread *t) { assert(!pthread_join(t->tid,NULL)); }
static void threadClose(Thread *t) { (void)t; ++closes; }
static void ueventCreate(UEvent *e,bool autoclear) {
    assert(autoclear); pthread_mutex_init(&e->lock,NULL); pthread_cond_init(&e->cv,NULL); e->set=false;
}
static void ueventSignal(UEvent *e) {
    pthread_mutex_lock(&e->lock); e->set=true; pthread_cond_signal(&e->cv); pthread_mutex_unlock(&e->lock);
}
#define waiterForUEvent(e) (e)
static void waitSingle(UEvent *e,uint64_t timeout) {
    (void)timeout; pthread_mutex_lock(&e->lock);
    while (!e->set) pthread_cond_wait(&e->cv,&e->lock);
    e->set=false; pthread_mutex_unlock(&e->lock);
}
enum {VIEW_LIBRARY, VIEW_FILES, VIEW_SAVES, GAME_COLUMNS=4,GAME_ROWS=2,TILE_STRIDE=498,GRID_Y=222,GRID_BOTTOM=938};
'''
fakes = r'''
typedef struct {
    Entry *items; size_t count, selected, next_cover, cover_warm;
    int view; double scroll; char cache_dir[512], switch_keys[512];
    bool scanning;
    CoverSlot covers[16];
    CoverWorker cover_worker;
} Browser;
static pthread_t ui;
static atomic_int started, reads, disk_reads, writes;
static atomic_bool release;
static void pause_ms(long ms) {struct timespec n={ms/1000,(ms%1000)*1000000}; nanosleep(&n,NULL);}
static void assert_worker(void) { assert(!pthread_equal(pthread_self(),ui)); }
void cover_clear(Cover *cover) { free(cover->pixels); *cover=(Cover){0}; }
static void put_pixels(Cover *out, unsigned char byte) {
    out->pixels=malloc(4); assert(out->pixels); memset(out->pixels,byte,4); out->width=out->height=1;
}
bool iz_library_cover_exists(const char *dir, uint64_t key) {
    assert_worker(); (void)dir; return key!=4;
}
bool iz_library_cover_read(const char *dir,uint64_t key,Cover *out) {
    assert_worker(); (void)dir; ++disk_reads;
    if (key!=2) return false;
    put_pixels(out,2); return true;
}
bool iz_library_cover_write(const char *dir,uint64_t key,const Cover *out) {
    assert_worker(); assert(*dir && key && out->pixels); ++writes; return true;
}
static bool read_game_cover(const char *keys,const Entry *e,const char *path,Cover *out) {
    assert_worker(); assert(!strcmp(keys,"keys") && strstr(path,e->name));
    ++reads; ++started;
    while (!atomic_load(&release)) pause_ms(1);
    if (e->art_key==5) return false;
    put_pixels(out,(unsigned char)e->art_key); return true;
}
static const char *view_path(const Browser *b) { return b->view==VIEW_LIBRARY?"sdmc:/":"sdmc:/files"; }
static bool join_path(char dst[512],const char *base,const char *name) {
    int n=snprintf(dst,512,"%s/%s",base,name); return n>0 && n<512;
}
'''
main = r'''
static void wait_for(atomic_int *n, int value) {
    for (unsigned i=0;i<2000 && atomic_load(n)<value;++i) pause_ms(1);
    assert(atomic_load(n)>=value);
}
static void ready(CoverWorker *work) {
    for (unsigned i=0;i<2000 && !atomic_load(&work->ready);++i) pause_ms(1);
    assert(atomic_load(&work->ready));
}
int main(void) {
    ui=pthread_self();
    Entry list[32]={0};
    for (unsigned i=0;i<32;++i) {
        snprintf(list[i].name,sizeof list[i].name,"Game-%u",i);
        list[i].nup=true; list[i].art_key=i+1;
    }
    Browser b={.items=list,.count=32,.scanning=true};
    strcpy(b.cache_dir,"cache"); strcpy(b.switch_keys,"keys");
    assert(!load_next_cover(&b,false)); wait_for(&started,1);
    for (unsigned i=0;i<1000;++i) { b.selected=i%32; assert(!load_next_cover(&b,false)); }
    assert(b.cover_worker.busy && !find_cover(&b,&list[0]) && disk_reads==1);
    clear_covers(&b); b.selected=1; atomic_store(&release,true);
    ready(&b.cover_worker); assert(!load_next_cover(&b,false));
    ready(&b.cover_worker); assert(take_cover(&b));
    assert(!find_cover(&b,&list[0]) && find_cover(&b,&list[1])->image.pixels[0]==2);
    b.selected=4; load_next_cover(&b,false); ready(&b.cover_worker); assert(!take_cover(&b));
    assert(find_cover(&b,&list[4]) && !find_cover(&b,&list[4])->image.pixels);
    int prior=reads; b.view=VIEW_FILES; load_next_cover(&b,false); assert(!b.cover_worker.busy && reads==prior);
    b.selected=3; load_next_cover(&b,false); ready(&b.cover_worker); assert(take_cover(&b));
    assert(find_cover(&b,&list[3])->image.pixels[0]==4);
    // With prefetch disabled, neighboring visible cells still load. Do not fetch
    // offscreen artwork just because an on-screen cover completed.
    b.view=VIEW_LIBRARY; b.selected=3; b.scanning=false;
    for (unsigned i=0;i<8;i++) {
        load_next_cover(&b,false);
        if (b.cover_worker.busy) { ready(&b.cover_worker); take_cover(&b); }
    }
    for(unsigned i=0;i<8;i++) assert(find_cover(&b,&list[i]));
    assert(!find_cover(&b,&list[8]) && b.cover_warm==0);
    int previous_writes=writes;
    b.view=VIEW_LIBRARY; queue_cover(&b,&list[3],true);
    ready(&b.cover_worker); assert(!take_cover(&b) && writes==previous_writes+1);
    b.selected=16; load_next_cover(&b,false); ready(&b.cover_worker);
    clear_covers(&b); assert(!take_cover(&b) && !find_cover(&b,&list[16]));
    stop_cover_worker(&b.cover_worker); clear_covers(&b); assert(creates==1 && closes==1);
    Browser broken={.items=list,.count=32}; fail_create=1;
    load_next_cover(&broken,false); load_next_cover(&broken,false);
    assert(broken.cover_worker.unavailable && !broken.cover_worker.busy && creates==2 && closes==1);
}
'''
code = (preamble + worker_type + cover_type + fakes + extract("static const CoverSlot *find_cover(", "static void cover_pixels(")
        + extract("static bool has_cover_source(", '#include "cover_worker.inc"') + worker + main)
with tempfile.TemporaryDirectory() as temp:
    path=Path(temp); (path/"test.c").write_text(code)
    subprocess.run(["cc","-O2","-std=gnu17","-Wall","-Wextra","-Werror","-pthread","-Isrc",path/"test.c","-o",path/"check"],
                   cwd=root,check=True)
    subprocess.run([path/"check"],check=True,timeout=10)
print("A blocked cover read allowed 1,000 focus changes. Cache hits, unavailable artwork, stale results, warm reads and shutdown passed.")
