#include "../src/game_card.h"
#include "../src/shortcut_catalog.h"
#include "../src/usb_prepare.h"
#include <inttypes.h>
#include <openssl/sha.h>
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
typedef IzLibraryEntry Entry;
typedef struct { pthread_t id; void (*fn)(void *); void *context; } Thread;
typedef sem_t UEvent;
typedef int Result;
#define R_SUCCEEDED(rc) ((rc)==0)
#define R_FAILED(rc) ((rc)!=0)
#define waiterForUEvent(e) (e)
enum { DIALOG_NONE, DIALOG_SETTINGS, DIALOG_OPTIONS, GAME_OPTION_IZ2S };
typedef struct {
    Thread thread; UEvent wake; atomic_bool done,stop,stopping;
    bool started,unavailable,wanted,active,host_usable,reading_dates,exporting,layered1;
    IzShortcutDetail detail;
    bool reuse_details, exported;
    IzRecentCard *recent; unsigned recent_count,next_recent;
    uint64_t generation,request_generation,host_id,selected_at; const char *self;
    Entry key,request; IzGameCardDetails result; IzCardTimes times;
} CardWorker;
typedef struct { CardWorker card; Entry *items; unsigned selected,count; int dialog;
    bool library,card_ready; IzGameCardDetails card_details;
    IzShortcuts *detail_list; uint64_t details_due;
    Entry options_game; char shortcut_status[112];
    struct { bool layered1; } original_global_settings;
    struct { struct {bool usable;} support; } layered; uint64_t host_program_id;
} Browser;
static bool fail;
static unsigned creates,joins,closes;
static atomic_int reads,dates;
static atomic_bool block_read,block_dates;
static bool library_game(Browser *b) { return b->library && b->count; }
static void history_profile_names(IzSaveProfiles *p) {(void)p;}
static void ueventCreate(UEvent *e,bool reset) {assert(reset && !sem_init(e,0,0));}
static void ueventSignal(UEvent *e) {assert(!sem_post(e));}
static void waitSingle(UEvent *e,uint64_t timeout) {
    assert(timeout==UINT64_MAX);
    int r; do { r=sem_wait(e); } while (r && errno==EINTR); assert(!r);
}
static int threadCreate(Thread*t,void(*run)(void*),void *context,void *s,unsigned room,int pr,int core) {
    (void)s;(void)room;(void)pr;(void)core; t->fn=run;t->context=context;++creates;return fail ? 1:0;
}
static void *entrypoint(void *p) {Thread *t=p;t->fn(t->context);return NULL;}
static int threadStart(Thread *t) {return pthread_create(&t->id,NULL,entrypoint,t);}
static void threadWaitForExit(Thread*t) {++joins; assert(!pthread_join(t->id,NULL));}
static void threadClose(Thread*t) {(void)t;++closes;}
void iz_game_card_read(const char *s,const Entry*g,bool h,uint64_t t,void(*n)(IzSaveProfiles*),IzGameCardDetails*out) {
    (void)s;(void)h;(void)t;(void)n;++reads;
    while (atomic_load(&block_read)) usleep(100);
    *out=(IzGameCardDetails){.slot=1};
    out->times.modified.state=IZ_CARD_TIME_READING;
    snprintf(out->route,sizeof out->route,"Game %llu",(unsigned long long)g->title_id);
}
void iz_game_card_times(const char *s,const Entry *g,const IzGameCardDetails *details,
                        IzSaveContinue run,void *context,IzCardTimes *times) {
    (void)s;(void)details; ++dates;
    while (run(context) && atomic_load(&block_dates)) usleep(100);
    *times=(IzCardTimes){.modified={IZ_CARD_TIME_FOUND,(time_t)g->title_id}};
}
#define IZ_NUP_VERSION "1.2.3"
#define sha256CalculateHash(dst,src,n) SHA256((const unsigned char*)(src),n,dst)
static bool game_option_available(const Entry *g,unsigned option){return g->title_id && option==GAME_OPTION_IZ2S;}
static bool host_blocks_game(const Browser *b,const Entry *g){(void)b;(void)g;return false;}
static bool quick_layered_game(const Browser *b,const Entry *g){(void)b;return g->nup;}
static const char *switch1_format(const Entry *g){(void)g;return "NSP";}
#include "card-fixture.inc"
#include "../src/game_card_worker.inc"
#include "../src/shortcut_details.inc"
static void finish_job(CardWorker *w) {
    for (unsigned i=0;i<5000 && !atomic_load(&w->done);++i) usleep(100);
    assert(atomic_load(&w->done));
}
int main(void) {
    Entry games[]={{.title_id=1,.name="a"},{.title_id=2,.name="b"},{.name="c",.nup=true}};
    Browser b={.count=3,.library=true,.items=games};
    uint64_t now=0;
    assert(start_card_reader(&b.card));
    atomic_store(&block_read,true);
    assert(update_game_card(&b,"app",now,false) && !b.card.active);
    update_game_card(&b,"app",IZ_CARD_BASICS_NS-1,false); assert(!b.card.active);
    now=IZ_CARD_BASICS_NS;
    update_game_card(&b,"app",now,false); assert(b.card.active && !b.card.reading_dates);
    for(unsigned i=0;i<1000;++i) {
        b.selected=1-b.selected;
        assert(update_game_card(&b,"app",++now,false) && !b.card_ready);
    }
    b.selected=1; update_game_card(&b,"app",++now,false);
    atomic_store(&block_read,false); finish_job(&b.card);
    now+=IZ_CARD_BASICS_NS; update_game_card(&b,"app",now,false);
    assert(!b.card_ready && b.card.active); finish_job(&b.card);
    assert(update_game_card(&b,"app",now,false) && !strcmp(b.card_details.route,"Game 2"));
    assert(!b.card.active && !dates && reads==2 && !joins);
    // Detailed recursive timestamps wait until the selection has settled.
    now+=IZ_CARD_SETTLE_NS; update_game_card(&b,"app",now,false); assert(!b.card.active);
    update_game_card(&b,"app",now,true); finish_job(&b.card);
    assert(update_game_card(&b,"app",now,true) && b.card_details.times.modified.when==2);
    b.selected=2; assert(update_game_card(&b,"app",++now,false) && !b.card_ready);
    b.selected=1; assert(update_game_card(&b,"app",++now,false) && b.card_ready && !b.card.active);
    assert(b.card.recent_count==1 && dates==1 && reads==2 && creates==1);
    // Expiration and edits invalidate cached metadata; a blocked date walk yields on leaving the menu.
    b.selected=0;update_game_card(&b,"app",++now,false);
    now+=IZ_CARD_REUSE_NS; b.selected=1;update_game_card(&b,"app",now,true); assert(!b.card_ready);
    now+=IZ_CARD_BASICS_NS; update_game_card(&b,"app",now,true); finish_job(&b.card);
    update_game_card(&b,"app",++now,true); assert(b.card_ready && reads==3);
    atomic_store(&block_dates,true);
    now+=IZ_CARD_SETTLE_NS; update_game_card(&b,"app",now,true); assert(b.card.active && b.card.reading_dates);
    b.dialog=DIALOG_SETTINGS; update_game_card(&b,"app",++now,true); finish_job(&b.card);
    update_game_card(&b,"app",++now,true); assert(!b.card_ready && !b.card.recent_count && !b.card.active);
    // Interrupt a pinned game's date walk and change the visible game. The
    // abandoned result must never become the selected card or a disk record.
    games[0].bytes=UINT64_C(3)<<30;
    games[0].nup=true;games[0].package_version=9;
    IzShortcuts list={.count=1};describe_shortcut(&games[0],list.entries);
    b.detail_list=&list;b.details_due=1;b.dialog=DIALOG_OPTIONS;b.options_game=games[0];
    publish_next_card(&b,"app");assert(b.card.active && b.card.exporting);
    b.dialog=DIALOG_NONE;b.selected=1;update_game_card(&b,"app",++now,false);finish_job(&b.card);
    update_game_card(&b,"app",++now,false);
    assert(!b.card.active && !b.card_ready && b.details_due==1);
    char file[128];snprintf(file,sizeof file,"sd/shortcuts/v1/details/%s.brd",list.entries[0].id);
    assert(access(file,F_OK)!=0);
    atomic_store(&block_dates,false);
    b.dialog=DIALOG_OPTIONS;update_game_card(&b,"app",++now,false);
    publish_next_card(&b,"app");finish_job(&b.card);update_game_card(&b,"app",++now,false);
    assert(!b.details_due && !b.card.active && b.card.exported);
    IzShortcutDetail d={0};FILE *f=fopen(file,"rb");
    assert(f && fread(&d,1,sizeof d,f)==1600 && fgetc(f)==EOF && !fclose(f));
    assert(!memcmp(d.magic,"BRSCARD1",8)&&!strcmp(d.route,"Game 1")&&!strcmp(d.modified,"1970-01-01 00:00 UTC"));
    assert(!strcmp(d.format,"NUP")&&!strcmp(d.size,"3.0 GiB")&&!strcmp(d.version,"NUP v9"));
    assert(!strcmp(d.id,list.entries[0].id)&&!strcmp(d.revision,list.entries[0].revision));
    assert(!strcmp(d.source,"a")&&!strcmp(d.title,"a")&&!d.hint[0]);
    queue_selected_detail(&b,&games[1]);assert(!b.details_due);
    queue_selected_detail(&b,&games[0]);assert(b.details_due==1);
    games[0].bytes++;publish_next_card(&b,"app");assert(!b.card.active&&!b.details_due);
    iz_shortcut_detail_remove(list.entries[0].id);assert(access(file,F_OK)!=0);
    puts("List export: real worker, title identity, size, version, dates, cancellation and removal passed.");
    card_worker_join(&b.card); assert(creates==1 && joins==1 && closes==1);
    Browser broken={.count=3,.library=true,.items=games};fail=true;
    update_game_card(&broken,"app",now,false); update_game_card(&broken,"app",now+IZ_CARD_BASICS_NS,false);
    assert(broken.card_ready && strstr(broken.card_details.route,"Could not"));
    assert(!update_game_card(&broken,"app",now+IZ_CARD_SETTLE_NS,true) && creates==2);
    puts("1,000 focus changes during blocked I/O, basic details requested after 32 ms during a hold, timestamps after settling, one worker, stale results discarded.");
}
