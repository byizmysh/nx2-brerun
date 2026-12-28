"""Block real cover scheduling on a fixture read while navigating and invalidating the catalog."""
from pathlib import Path
import base64
import subprocess
import sys
import os
import tempfile

root = Path(__file__).resolve().parents[1]
stb = os.environ.get("IZ2S_STB_INCLUDE",root.parents[2]/"modules/kaihen-sd-loader/vendor/seedswap/seedswap/source/vendor")
browser = (root / "src/browser.c").read_text()
worker = (root / "src/cover_worker.inc").read_text()
def extract(start, end):
    return browser[browser.index(start):browser.index(end, browser.index(start))]

worker_type = extract("typedef struct {\n    Thread thread;\n    UEvent wake;", "} CachedCovers;") + "} CachedCovers;\n"
cover_type = extract("typedef struct {\n    char name[512];\n    uint64_t key;", "typedef struct {\n    IzGameCardDetails card_details;")
preamble = r'''
#define _POSIX_C_SOURCE 200809L
#include "folder_art.h"
#include "library_gallery.h"
#include "library_preferences.h"
#include "library_list.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef IzLibraryEntry Entry;
typedef struct { pthread_t tid; void (*fn)(void *); void *ctx; bool cached; } Thread;
typedef struct { pthread_mutex_t lock; pthread_cond_t cv; bool set; } UEvent;
typedef int Result;
#define R_SUCCEEDED(c) ((c)==0)
#define R_FAILED(c) ((c)!=0)
static int creates, closes, fail_create, fail_cache_create;
static atomic_uint_fast64_t clock_ns;
static uint64_t armGetSystemTick(void) { return atomic_load(&clock_ns); }
static uint64_t armTicksToNs(uint64_t ticks) { return ticks; }
static _Thread_local bool cache_reader;
static void *entrypoint(void *p) { Thread *t=p; cache_reader=t->cached; t->fn(t->ctx); return NULL; }
static Result threadCreate(Thread *t, void (*fn)(void *), void *ctx, void *s, int n, int prio, int core) {
    (void)s; (void)n; (void)prio; (void)core; ++creates;
    t->fn=fn; t->ctx=ctx; t->cached=(n==0x10000); return fail_create || (fail_cache_create && n==0x10000);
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
enum {VIEW_LIBRARY, VIEW_FILES, VIEW_SAVES, GAME_COLUMNS=4,GAME_ROWS=2,GAME_PAGE=8,FILE_PAGE=9,TILE_STRIDE=498,GRID_Y=222,GRID_BOTTOM=938};
'''
fakes = r'''
typedef struct {
    Entry *items; size_t count, selected, next_cover, cover_warm;
    int view; double scroll; char cache_dir[512], switch_keys[512];
    bool scanning;
    CoverSlot covers[BR_GALLERY_PAGE + 2];
    Cover banner;
    uint64_t banner_id, banner_epoch;
    IzLibrarySettings original_global_settings;
    size_t first,library_column;
    struct { char path[10]; } launch_focus;
    CoverWorker cover_worker;
    CachedCovers cached_covers;
} Browser;
static BrCards br_cards;
static BrLibraryPrefs card_prefs;
static BrCardView card_view;
static BrFolderPage folder_page;
static struct { unsigned row,group_count,scope; const char *groups[6]; } card_tools;
static atomic_int folders_started;
static pthread_t ui;
static atomic_int started, reads, disk_reads, writes;
static atomic_bool release, release_cache, repaired;
static atomic_int blocked_cache, fast_count;
static unsigned fast_order[128];
static unsigned block_key;
static _Thread_local bool archive_reader;
static bool real_disk;
bool __real_iz_library_cover_read(const char *, uint64_t, Cover *);
bool __real_iz_library_cover_exists(const char *, uint64_t);
bool __real_iz_library_cover_write(const char *, uint64_t, const Cover *);
static void pause_ms(long ms) {struct timespec n={ms/1000,(ms%1000)*1000000}; nanosleep(&n,NULL);}
static void assert_worker(void) { assert(!pthread_equal(pthread_self(),ui)); }
static void put_pixels(Cover *out, unsigned char byte) {
    out->pixels=malloc(4); assert(out->pixels); memset(out->pixels,byte,4); out->width=out->height=1;
}
bool __wrap_br_folder_read(const char *dir,unsigned scope,const char *name,Cover *out) {
    assert_worker();
    atomic_fetch_add(&folders_started,1);
    while (!atomic_load(&release)) pause_ms(1);
    assert(!strcmp(dir,"cards"));
    if (!strcmp(name,"missing")) return false;
    put_pixels(out,name[0]+scope);
    return true;
}
bool __wrap_iz_library_cover_exists(const char *dir, uint64_t key) {
    assert_worker(); return real_disk ? __real_iz_library_cover_exists(dir,key) : key!=4 && key!=5;
}
bool __wrap_iz_library_cover_read(const char *dir,uint64_t key,Cover *out) {
    assert_worker(); (void)dir; ++disk_reads;
    if (real_disk) {
        if (cache_reader) {
            fast_order[atomic_fetch_add(&fast_count,1)]=(unsigned)key;
            if (key==block_key) {
                ++blocked_cache;
                while (!atomic_load(&release_cache)) pause_ms(1);
            }
        }
        return __real_iz_library_cover_read(dir,key,out);
    }
    if (key!=2) return false;
    put_pixels(out,2); return true;
}
bool __wrap_iz_library_cover_write(const char *dir,uint64_t key,const Cover *out) {
    assert_worker(); assert(*dir && key && out->pixels && archive_reader); ++writes;
    return !real_disk || __real_iz_library_cover_write(dir,key,out);
}
static bool read_original_cover(const char *keys,const Entry *e,const char *path,Cover *out) {
    assert_worker(); assert(!strcmp(keys,"keys") && strstr(path,e->name));
    archive_reader=true; ++reads; ++started;
    while (!atomic_load(&release)) pause_ms(1);
    if (e->art_key==5 && !atomic_load(&repaired)) return false;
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
static void legacy(void) {
    ui=pthread_self();
    Entry list[32]={0};
    for (unsigned i=0;i<32;++i) {
        snprintf(list[i].name,sizeof list[i].name,"Game-%u",i);
        list[i].nup=true; list[i].art_key=i+1;
    }
    Browser b={.items=list,.count=32,.scanning=true,.cached_covers.unavailable=true};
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
    // A previous visible miss must suppress both off-screen and on-screen rereads.
    prior=reads;
    queue_cover(&b,&list[4],true); ready(&b.cover_worker); take_cover(&b);
    queue_cover(&b,&list[4],false); ready(&b.cover_worker); take_cover(&b);
    assert(reads==prior);
    // Expiration and explicit refresh each permit a fresh attempt. A failed
    // speculative attempt must also allow the first visible read.
    atomic_store(&clock_ns,UINT64_C(10000000001));
    queue_cover(&b,&list[4],true); ready(&b.cover_worker); take_cover(&b);
    assert(reads==prior+1);
    queue_cover(&b,&list[4],true); ready(&b.cover_worker); take_cover(&b);
    assert(reads==prior+1);
    queue_cover(&b,&list[4],false); ready(&b.cover_worker); take_cover(&b);
    assert(reads==prior+2);
    Entry replaced=list[4];
    replaced.art_key=91;
    queue_cover(&b,&replaced,false); ready(&b.cover_worker);
    assert(take_cover(&b) && find_cover(&b,&replaced)->image.pixels[0]==91 && reads==prior+3);
    ++b.cover_worker.epoch;
    queue_cover(&b,&list[4],false); ready(&b.cover_worker); take_cover(&b);
    assert(reads==prior+4);
    atomic_store(&clock_ns,UINT64_C(20000000002));
    atomic_store(&repaired,true);
    b.selected=4;
    assert(!find_cover(&b,&list[4]));
    load_next_cover(&b,false); ready(&b.cover_worker);
    assert(take_cover(&b) && find_cover(&b,&list[4])->image.pixels[0]==5 && reads==prior+5);
    atomic_store(&repaired,false);
    b.selected=16; load_next_cover(&b,false); ready(&b.cover_worker);
    clear_covers(&b); assert(!take_cover(&b) && !find_cover(&b,&list[16]));
    stop_cover_worker(&b.cover_worker); clear_covers(&b); assert(creates==1 && closes==1);
    Browser broken={.items=list,.count=32}; fail_create=1;
    load_next_cover(&broken,false); load_next_cover(&broken,false);
    assert(broken.cover_worker.unavailable && !broken.cover_worker.busy && creates==2 && closes==1);
}

static void batch_ready(CachedCovers *cache) {
    for (unsigned i=0;i<2000 && !atomic_load(&cache->done);++i) pause_ms(1);
    assert(atomic_load(&cache->done));
}

static Browser catalog(Entry list[24], const char *path) {
    Browser b={.items=list,.count=24,.scanning=true};
    strcpy(b.cache_dir,path); strcpy(b.switch_keys,"keys");
    for (unsigned i=0; i<24; ++i) {
        snprintf(list[i].name,sizeof list[i].name,"Game-%u",i);
        list[i].nup=true; list[i].art_key=i+1;
    }
    return b;
}

static void seed(const char *dir, unsigned key) {
    // Match the existing 256x256 on-card RGBA format.
    const size_t bytes=256*256*4;
    Cover cover={.pixels=malloc(bytes),.width=256,.height=256};
    assert(cover.pixels);
    memset(cover.pixels,key,bytes);
    assert(__real_iz_library_cover_write(dir,key,&cover));
    cover_clear(&cover);
}

static void expect_cover(Browser *b, size_t i) {
    const CoverSlot *s=find_cover(b,&b->items[i]);
    assert(s && s->image.pixels && s->image.pixels[0]==i+1);
}

static void close_browser(Browser *b) {
    stop_cached_covers(&b->cached_covers);
    stop_cover_worker(&b->cover_worker);
    clear_covers(b);
}

static void reset_fixture(unsigned pause_key) {
    atomic_store(&release,false); atomic_store(&release_cache,false);
    block_key=pause_key;
    atomic_store(&fast_count,0); atomic_store(&blocked_cache,0);
}

// Race an already-running failed source read with a valid file supplied to
// the cache reader. Exercise both orders without blocking the UI or relying
// on thread timing.
static void race_available_cover(const char *path, bool source_first) {
    Entry list[24]={0}; Browser b=catalog(list,path);
    b.count=1; list[0].art_key=5;
    iz_library_cover_forget(path,5);
    reset_fixture(5);
    const int prior=started;
    queue_cover(&b,&list[0],false);
    wait_for(&started,prior+1);
    seed(path,5);
    assert(!update_cached_covers(&b,0,1));
    wait_for(&blocked_cache,1);
    if (source_first) {
        atomic_store(&release,true); ready(&b.cover_worker);
        assert(!take_cover(&b));
        const CoverSlot *s=find_cover(&b,&list[0]);
        assert(s && !s->image.pixels);
    }
    atomic_store(&release_cache,true); batch_ready(&b.cached_covers);
    assert(update_cached_covers(&b,0,1));
    const CoverSlot *s=find_cover(&b,&list[0]);
    assert(s && s->image.pixels && s->image.pixels[0]==5);
    if (!source_first) {
        atomic_store(&release,true); ready(&b.cover_worker);
        assert(!take_cover(&b));
    }
    size_t seen=0;
    for (size_t i=0;i<16;++i)
        if (b.covers[i].used && b.covers[i].key==5) ++seen;
    assert(seen==1 && find_cover(&b,&list[0])==s && s->image.pixels[0]==5);
    // Even an older empty duplicate in a lower slot cannot mask valid pixels.
    assert(s==&b.covers[0]);
    b.covers[1]=b.covers[0];
    b.covers[0].image=(Cover){0};
    b.covers[0].retry_at=cover_retry_deadline();
    assert(find_cover(&b,&list[0])==&b.covers[1]);
    close_browser(&b);
    iz_library_cover_forget(path,5);
}

static void cold_archive(const char *path) {
    Entry list[24]={0};
    Browser b=catalog(list,path);
    for (unsigned k=2; k<=9; ++k) if (k!=5) seed(path,k);
    char corrupt[600]; snprintf(corrupt,sizeof corrupt,"%s/0000000000000003.rgba",path);
    FILE *file=fopen(corrupt,"wb"); assert(file); fputs("short",file); fclose(file);
    // Pause on key 4: two reads have published, but the batch has not finished.
    reset_fixture(4);
    int prior=reads, prior_writes=writes;
    assert(!load_next_cover(&b,false)); wait_for(&blocked_cache,1);
    assert(load_next_cover(&b,false)); expect_cover(&b,1);
    wait_for(&started,prior+1); // real archive fallback remains blocked
    assert(!find_cover(&b,&list[0]) && !find_cover(&b,&list[2]));
    assert(!atomic_load(&b.cached_covers.done));
    // Keep the UI idle while the remaining cached images are read.
    atomic_store(&release_cache,true); batch_ready(&b.cached_covers);
    assert(fast_count==8); for(unsigned i=0;i<8;i++) assert(fast_order[i]==i+1);
    assert(load_next_cover(&b,false));
    for(unsigned i=1;i<8;i++) if(i!=2 && i!=4) expect_cover(&b,i);
    assert(!find_cover(&b,&list[8]) && !find_cover(&b,&list[4]));
    for(unsigned i=0;i<1000;i++) assert(!load_next_cover(&b,false));
    assert(fast_count==8 && reads==prior+1 && writes==prior_writes && !b.cached_covers.busy);
    // Release the archive, then allow corrupt and missing .rgba files to
    // use exactly the normal source fallback in the original UI order.
    atomic_store(&release,true); ready(&b.cover_worker);
    assert(load_next_cover(&b,false)); expect_cover(&b,0);
    ready(&b.cover_worker); assert(load_next_cover(&b,false)); expect_cover(&b,2);
    ready(&b.cover_worker); assert(!load_next_cover(&b,false));
    assert(find_cover(&b,&list[4]) && !find_cover(&b,&list[4])->image.pixels);
    assert(reads==prior+3 && writes==prior_writes+2 && !b.cover_worker.busy);
    close_browser(&b);
}

static void hot_page(const char *path) {
    Entry list[24]={0};
    Browser b=catalog(list,path);
    int prior_writes=writes, prior_reads=reads;
    for (unsigned k=1;k<=24;k++) seed(path,k);
    b.selected=6;
    reset_fixture(2);
    assert(!load_next_cover(&b,false)); wait_for(&blocked_cache,1);
    assert(load_next_cover(&b,false));
    expect_cover(&b,6); expect_cover(&b,0);
    assert(!find_cover(&b,&list[1]) && !b.cover_worker.started);
    assert(!atomic_load(&b.cached_covers.done));
    b.selected=5;
    assert(!load_next_cover(&b,false) && !atomic_load(&b.cached_covers.cancel));
    atomic_store(&release_cache,true);
    batch_ready(&b.cached_covers);
    const unsigned order[]={7,1,2,3,4,5,6,8};
    for (unsigned i=0;i<8;i++) assert(fast_order[i]==order[i]);
    assert(fast_count==8 && load_next_cover(&b,false));
    for(unsigned i=0;i<8;i++) expect_cover(&b,i);
    assert(!b.cached_covers.busy && !b.cover_worker.started);
    // New selection and an in-between row expose 12 tiles. At most 8 ready
    // images are held per batch, and the off-screen selection comes first.
    b.selected=20; b.scroll=2*TILE_STRIDE+400;
    assert(!load_next_cover(&b,false)); batch_ready(&b.cached_covers);
    assert(load_next_cover(&b,false)); batch_ready(&b.cached_covers);
    assert(load_next_cover(&b,false));
    assert(fast_count==21 && fast_order[8]==21);
    for(unsigned i=9;i<21;i++) assert(fast_order[i]==i);
    for(unsigned i=8;i<21;i++) expect_cover(&b,i);
    assert(reads==prior_reads && writes==prior_writes && !b.cover_worker.started);
    close_browser(&b);
}

static void move_and_invalidate(const char *path) {
    Entry list[24]={0}; Browser b=catalog(list,path);
    reset_fixture(1);
    assert(!load_next_cover(&b,false)); wait_for(&blocked_cache,1);
    for(unsigned i=0;i<1000;i++) {
        b.selected=8+i%8; b.scroll=2*TILE_STRIDE;
        assert(!load_next_cover(&b,false));
    }
    assert(b.cached_covers.busy && atomic_load(&b.cached_covers.cancel));
    atomic_store(&release_cache,true); batch_ready(&b.cached_covers);
    assert(!load_next_cover(&b,false)); batch_ready(&b.cached_covers);
    assert(fast_count==9 && fast_order[1]==16);
    clear_covers(&b); b.count=0;
    assert(!load_next_cover(&b,false));
    if (b.cached_covers.busy) { // Reclaim the discarded old epoch on its own thread.
        assert(!b.cached_covers.count); batch_ready(&b.cached_covers); assert(!load_next_cover(&b,false));
    }
    assert(!b.cached_covers.busy);
    for(unsigned i=0;i<24;i++) assert(!find_cover(&b,&list[i]));
    b.count=24; b.selected=0; b.scroll=0;
    assert(!load_next_cover(&b,false)); batch_ready(&b.cached_covers);
    assert(load_next_cover(&b,false)); expect_cover(&b,0);
    close_browser(&b);
}

static void fallback(const char *path) {
    Entry list[24]={0}; Browser b=catalog(list,path);
    fail_cache_create=1;
    assert(!load_next_cover(&b,false) && b.cached_covers.unavailable && b.cover_worker.busy);
    ready(&b.cover_worker); assert(take_cover(&b)); expect_cover(&b,0);
    fail_cache_create=0;
    close_browser(&b);
}

static void custom_recovery(const char *path) {
    Entry list[24]={0}; Browser b=catalog(list,path);
    b.count=1;
    strcpy(br_cards.dir,path);
    BrCard row={.id=2,.cover=UINT64_C(0xe33a5fb58d1fbf8c)};
    list[0].title_id=row.id;
    br_card_apply(&(BrCards){.rows=&row,.count=1},list);
    // Older versions could write a fallback under this PNG's custom key.
    const uint64_t legacy_key=UINT64_C(0xf4e3ed4fc008bd4f);
    unsigned char wrong[]={42,42,42,255};
    assert(__real_iz_library_cover_write(path,legacy_key,&(Cover){wrong,1,1}));
    assert(list[0].art_key!=legacy_key);
    reset_fixture(0);
    atomic_store(&release,true);
    int before=writes, opened=reads;
    queue_cover(&b,list,true); ready(&b.cover_worker);
    assert(!take_cover(&b) && writes==before && reads==opened);
    assert(!load_next_cover(&b,false)); batch_ready(&b.cached_covers);
    assert(!load_next_cover(&b,false)); ready(&b.cover_worker);
    assert(take_cover(&b));
    const CoverSlot *s=find_cover(&b,list);
    assert(s && s->image.pixels[0]==(unsigned char)list[0].art_key && s->retry_at);
    uint64_t revision=s->revision;
    assert(reads==opened+1);
    // Keep the original visible on repeated failures without opening the game.
    for (int i=0;i<3;i++) {
        atomic_store(&clock_ns,s->retry_at);
        assert(!load_next_cover(&b,false));
        assert(find_cover(&b,list)==s && b.cover_worker.busy);
        ready(&b.cover_worker);
        assert(!take_cover(&b) && s->retry_at>atomic_load(&clock_ns));
        assert(s->revision==revision && writes==before && reads==opened+1);
    }
    Cover cached={0};
    assert(writes==before && !__real_iz_library_cover_read(path,list[0].art_key,&cached));
    char tmp[544],image[544];
    snprintf(tmp,sizeof tmp,"%s/restored.png",path);
    snprintf(image,sizeof image,"%s/art-%016llx.img",path,(unsigned long long)row.cover);
    assert(!rename(tmp,image));
    assert(!load_next_cover(&b,false) && !b.cover_worker.busy);
    atomic_store(&clock_ns,s->retry_at);
    assert(!load_next_cover(&b,false)); ready(&b.cover_worker);
    assert(take_cover(&b));
    s=find_cover(&b,list);
    assert(s && s->image.pixels[0]==255 && !s->retry_at && s->revision!=revision);
    assert(writes==before+1 && __real_iz_library_cover_read(path,list[0].art_key,&cached));
    assert(cached.pixels[0]==255 && reads==opened+1);
    cover_clear(&cached);
    close_browser(&b);
    puts("PASS legacy custom cache ignored, temporary fallback replaced after source recovery");
}

static double elapsed(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    return 1000.*t.tv_sec + t.tv_nsec/1000000.;
}
static int by_time(const void *a,const void *b) {
    double x=*(const double *)a,y=*(const double *)b;
    return (x>y)-(x<y);
}
static double timed_page(const char *path, bool batched) {
    Entry list[24]={0}; Browser b=catalog(list,path);
    b.cached_covers.unavailable=!batched;
    reset_fixture(0);
    const double start=elapsed();
    for (unsigned poll=0;;++poll) {
        load_next_cover(&b,false);
        if (find_cover(&b,&list[7])) break;
        assert(poll<500);
        pause_ms(4);
    }
    double ms=elapsed()-start;
    for (unsigned i=0;i<8;i++) expect_cover(&b,i);
    close_browser(&b);
    return ms;
}
static void benchmark(const char *path) {
    double serial[9],batched[9];
    for (unsigned i=0;i<9;i++) {
        if (i%2) {
            batched[i]=timed_page(path,true); serial[i]=timed_page(path,false);
        } else {
            serial[i]=timed_page(path,false); batched[i]=timed_page(path,true);
        }
    }
    qsort(serial,9,sizeof(double),by_time); qsort(batched,9,sizeof(double),by_time);
    printf("PC median of nine hot 8-cover pages, 4 ms UI poll, OS file cache: %.1f ms serial, %.1f ms batched.\n",serial[4],batched[4]);
}

static void collection_pages(void) {
    Browser b={0};
    strcpy(br_cards.dir,"cards");
    card_tools.group_count=5;
    char title[48]="Alpha";
    card_tools.groups[0]=title;
    card_tools.groups[1]="Bravo"; card_tools.groups[2]="Charlie";
    card_tools.groups[3]="Echo";
    card_tools.groups[4]="missing";
    card_tools.row=BR_GROUP;
    atomic_store(&release,false);
    assert(!tick_folder_page(&b,true)); wait_for(&folders_started,1);
    strcpy(title,"Zeta");
    for (int i=0;i<200;++i) assert(!tick_folder_page(&b,true));
    assert(!strcmp(b.cover_worker.folder,"Alpha") && folders_started==1);
    atomic_store(&release,true); ready(&b.cover_worker);
    assert(!tick_folder_page(&b,true)); // a renamed collection no longer owns this result
    assert(!folder_page.tiles[BR_GROUP].image.pixels);
    ready(&b.cover_worker); assert(tick_folder_page(&b,true));
    assert(folder_page.tiles[BR_GROUP].image.pixels[0]=='Z');
    ready(&b.cover_worker);
    card_tools.row=9;
    assert(!tick_folder_page(&b,true)); // discard previous page, start Echo
    ready(&b.cover_worker); assert(tick_folder_page(&b,true));
    assert(folder_page.tiles[0].image.pixels[0]=='E');
    ready(&b.cover_worker);
    for (int i=0;i<200;++i) assert(!tick_folder_page(&b,true));
    assert(folders_started==5 && !b.cover_worker.busy && !b.next_cover);
    assert(folder_page.tiles[1].checked && !folder_page.tiles[1].image.pixels);
    card_tools.row=BR_GROUP;
    atomic_store(&release,false);
    assert(!tick_folder_page(&b,true));
    wait_for(&folders_started,6);
    uint64_t generation=folder_page.generation;
    card_tools.scope=BR_FAVORITES;
    // The title and visible position are identical in the other section.
    assert(!tick_folder_page(&b,true) && folder_page.generation!=generation);
    atomic_store(&release,true); ready(&b.cover_worker);
    assert(!tick_folder_page(&b,true));
    assert(!folder_page.tiles[BR_GROUP].image.pixels);
    ready(&b.cover_worker);
    assert(tick_folder_page(&b,true));
    assert(folder_page.tiles[BR_GROUP].image.pixels[0]=='Z'+BR_FAVORITES);
    card_tools.scope=BR_SWITCH1;
    assert(!tick_folder_page(&b,true) && !folder_page.tiles[BR_GROUP].image.pixels);
    assert(!tick_folder_page(&b,false));
    ready(&b.cover_worker); assert(!take_cover(&b));
    assert(!folder_page.visible && !b.next_cover && !b.cover_worker.folder[0]);
    stop_cover_worker(&b.cover_worker);
}

static void gallery_page(const char *path) {
    Entry list[24]={0}; Browser b=catalog(list,path);
    b.original_global_settings.gallery=true;
    card_prefs.list=true;
    for (unsigned i=0;i<24;++i) {
        seed(path,i+1);
        list[i].hidden=i>=19;
    }
    reset_fixture(0);
    // No requests for a hidden selection or a stale pre-filter cursor.
    b.selected=19;
    assert(!load_next_cover(&b,true) && !b.cached_covers.busy && !b.cover_worker.busy);
    b.selected=b.count;
    assert(!load_next_cover(&b,true) && !b.cached_covers.busy && !b.cover_worker.busy);
    b.selected=0;
    for (unsigned turn=0;turn<3;++turn) {
        const unsigned first=turn==1?16:0,end=turn==1?19:16;
        for (unsigned poll=0;;++poll) {
            load_next_cover(&b,false);
            unsigned i=first;
            while (i<end && find_cover(&b,&list[i])) ++i;
            if (i==end) break;
            assert(poll<1000);
            pause_ms(1);
        }
        for (unsigned i=first;i<end;++i) expect_cover(&b,i);
        for (unsigned i=19;i<24;++i) assert(!find_cover(&b,&list[i]));
        // 18 slots hold all but one of these 19 games. On return, reading
        // the missing cover must not displace another visible cover.
        assert(fast_count==(turn==0 ? 16 : turn==1 ? 19 : 20));
        if (!turn) {
            move_game(&b,1,0); move_game(&b,0,1); assert(b.selected==9);
            move_game(&b,0,GAME_ROWS); assert(b.selected==18);
        } else if (turn==1) {
            move_game(&b,1,0); assert(b.selected==18);
            move_game(&b,0,-GAME_ROWS); assert(b.selected==2);
        }
    }
    // Only a settled selection may request a wide illustration.
    b.scanning=false;
    b.original_global_settings.focus=true;
    b.cover_warm=b.count;
    strcpy(br_cards.dir,path);
    list[2].title_id=77;
    load_next_cover(&b,false); assert(!b.cover_worker.banner_request);
    load_next_cover(&b,true); assert(b.cover_worker.banner_request==77);
    ready(&b.cover_worker); ++b.cover_worker.epoch;
    assert(!take_cover(&b) && !b.banner_id);
    load_next_cover(&b,true); ready(&b.cover_worker);
    b.selected=3;
    assert(!take_cover(&b) && !b.banner_id);
    b.selected=2;
    load_next_cover(&b,true); ready(&b.cover_worker);
    assert(!take_cover(&b) && b.banner_id==77 && !b.banner.pixels);
    load_next_cover(&b,true); assert(!b.cover_worker.banner_request);
    b.original_global_settings.focus=false;
    close_browser(&b);
    b.original_global_settings.gallery=false;
    move_game(&b,0,1); assert(b.selected==3); // retained List
    card_prefs.list=false;
    move_game(&b,0,1); assert(b.selected==7); // Classic Grid
    assert(br_focus_move(8,13,1,0)==9 && br_focus_move(9,13,0,-2)==0);
    assert(br_focus_move(8,13,0,2)==12 && br_focus_move(12,13,0,2)==12);
    assert(br_focus_move(3,13,0,1)==3 && br_focus_move(3,13,0,-1)==3);
    assert(br_gallery_columns(13)==7 && br_gallery_columns(16)==8);
    assert(br_gallery_move(2,13,0,1)==9 && br_gallery_move(9,13,0,-1)==2);
    assert(br_gallery_move(6,13,0,1)==12 && br_gallery_move(12,13,0,1)==12);
    assert(br_gallery_move(18,29,0,1)==25 && br_gallery_move(25,29,0,-1)==18);
    assert(br_gallery_move(18,29,0,-2)==2 && br_gallery_move(2,29,0,2)==18);
    for (size_t tail=1;tail<=16;tail++) {
        const size_t cols=tail<8?tail:br_gallery_columns(tail);
        for (size_t i=8;i<16;++i) {
            const size_t landing=br_gallery_move(i,16+tail,0,1);
            assert(landing>=16 && landing<16+cols);
            assert(br_gallery_move(landing,16+tail,0,-1)==landing-8);
        }
    }
    for (size_t n=0;n<50;++n) for(size_t i=0;i<=n;++i)
        for(int d=-2;d<=2;++d) {
            assert(br_focus_move(i,n,0,d)<(n?n:1));
            assert(br_gallery_move(i,n,0,d)<(n?n:1));
            assert(br_gallery_move(i,n,d,0)<(n?n:1));
        }
}
int main(int argc, char **argv) {
    assert(argc>=2); legacy(); fail_create=0; collection_pages(); real_disk=true;
    race_available_cover(argv[1],true); race_available_cover(argv[1],false);
    cold_archive(argv[1]); hot_page(argv[1]); move_and_invalidate(argv[1]); fallback(argv[1]);
    custom_recovery(argv[1]); gallery_page(argv[1]);
    if (argc>2) benchmark(argv[1]);

}
'''
code = (preamble + worker_type + cover_type + fakes + extract("static const CoverSlot *find_cover(", "static void cover_pixels(")
        + "\n#define BR_CARD_UI 1\n" + extract("enum CoverSource {", '#ifndef IZ_PREVIEW') + worker +
        extract("static size_t game_rows(", "static const char *view_path(") +
        extract("static void select_entry(", "static const Entry *find_game(") +
        extract("static void move_game(", "static u64 menu_buttons(") + main)
with tempfile.TemporaryDirectory() as temp:
    path=Path(temp); (path/"test.c").write_text(code)
    (path/"restored.png").write_bytes(base64.b64decode(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+sL9sAAAAASUVORK5CYII="))
    subprocess.run(["cc","-O2","-std=gnu17","-Wall","-Wextra","-Werror","-pthread","-ffunction-sections","-Wl,--gc-sections","-Isrc","-isystem",stb,path/"test.c",
                    "src/library_cache.c","src/folder_art.c","src/library_cards.c","src/cover.c",
                    "-Wl,--wrap=br_folder_read","-Wl,--wrap=iz_library_cover_read","-Wl,--wrap=iz_library_cover_write",
                    "-Wl,--wrap=iz_library_cover_exists","-o",path/"check"],
                   cwd=root,check=True)
    subprocess.run([path/"check",path,*sys.argv[1:]],check=True,timeout=10)
print("Cover workers passed: eight real 256x256 RGBA files per wake, first result before completion, neighboring hits during blocked archive I/O, scrolling, epoch changes, fallback and shutdown.")
