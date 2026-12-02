#include "../src/game_card.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
typedef IzLibraryEntry Entry;
typedef int Thread;
typedef int Result;
#define R_SUCCEEDED(rc) ((rc)==0)
#define R_FAILED(rc) ((rc)!=0)
enum { DIALOG_NONE, DIALOG_SETTINGS };
typedef struct {
    Thread thread; atomic_bool done,basics_ready,stop; bool wanted,active,host_usable;
    IzRecentCard recent[4]; unsigned recent_count,next_recent;
    uint64_t generation,request_generation,host_id,selected_at; const char *self;
    Entry key,request; IzGameCardDetails result; IzCardTimes times;
} CardWorker;
typedef struct { CardWorker card; Entry *items; unsigned selected,count; int dialog;
    bool library,card_ready; IzGameCardDetails card_details;
    struct { struct {bool usable;} support; } layered; uint64_t host_program_id;
} Browser;
static bool fail;
static int stopped_dates;
static int jobs,reads,joins,closes;
static void (*pending)(void *);
static void *job;
static bool library_game(Browser *b) { return b->library && b->count; }
static void history_profile_names(IzSaveProfiles *p) {(void)p;}
static int threadCreate(Thread*t,void(*run)(void*),void *context,void *s,unsigned room,int pr,int core) {
    (void)t;(void)s;(void)room;(void)pr;(void)core; pending=run;job=context;++jobs;return fail ? 1:0;
}
static int threadStart(Thread *t) {(void)t;return 0;}
static void threadWaitForExit(Thread*t) {(void)t;++joins;}
static void threadClose(Thread*t) {(void)t;++closes;}
void iz_game_card_read(const char *s,const Entry*g,bool h,uint64_t t,void(*n)(IzSaveProfiles*),IzGameCardDetails*out) {
    (void)s;(void)h;(void)t;(void)n;++reads;snprintf(out->route,sizeof out->route,"Game %llu",(unsigned long long)g->title_id);
}
void iz_game_card_times(const char *s,const Entry *g,const IzGameCardDetails *details,
                        IzSaveContinue run,void *context,IzCardTimes *times) {
    (void)s;(void)details;
    if (!run(context)) ++stopped_dates;
    else times->modified = (IzCardTime){IZ_CARD_TIME_FOUND,(time_t)g->title_id};
}
#include "../src/game_card_worker.inc"
int main(void) {
    Entry games[] = {{.title_id=1,.name="a"},{.title_id=2,.name="b"},{.name="c",.nup=true}};
    Browser b = {.count=3,.library=true,.items=games};
    uint64_t now = 0;
    assert(update_game_card(&b,"app",now,true) && !jobs && !b.card_ready);
    // Keys move the highlight each time. Covers and metadata must not delay it.
    for (unsigned i=0; i<100; ++i) {
        b.selected = 1 - b.selected;
        now += 90000000;
        assert(update_game_card(&b,"app",now,false));
        assert(!jobs && !reads && !b.card_ready);
    }
    update_game_card(&b,"app",now + IZ_CARD_SETTLE_NS - 1,true);
    assert(!jobs);
    now += IZ_CARD_SETTLE_NS;
    update_game_card(&b,"app",now,true);
    assert(jobs==1 && !b.card_ready);
    CardWorker *work = job;
    strcpy(work->result.route,"First part");
    atomic_store(&work->basics_ready,true);
    assert(update_game_card(&b,"app",now,true) && !strcmp(b.card_details.route,"First part"));
    pending(job);
    assert(update_game_card(&b,"app",now,true) && b.card_ready && b.card_details.times.modified.when==1);
    b.selected=1;
    assert(update_game_card(&b,"app",++now,true) && !b.card_ready);
    now += IZ_CARD_SETTLE_NS;
    update_game_card(&b,"app",now,true);
    assert(jobs==2);
    b.selected=0;
    assert(update_game_card(&b,"app",++now,false) && b.card_ready);
    assert(!strcmp(b.card_details.route,"Game 1") && jobs==2);
    pending(job);update_game_card(&b,"app",now,false);
    assert(joins==1);
    update_game_card(&b,"app",now,true);
    assert(stopped_dates==1 && joins==2 && !strcmp(b.card_details.route,"Game 1"));
    b.selected=2;
    assert(update_game_card(&b,"app",++now,false) && b.card_ready && !strcmp(b.card_details.route,iz_direct_card().route));
    // Expired, edited and rescanned entries may not reuse old account/mod information.
    now += IZ_CARD_REUSE_NS; b.selected=0;
    assert(update_game_card(&b,"app",now,true) && !b.card_ready);
    now += IZ_CARD_SETTLE_NS;update_game_card(&b,"app",now,true);pending(job);
    assert(update_game_card(&b,"app",now,true) && b.card_ready && jobs==3);
    b.dialog=DIALOG_SETTINGS;update_game_card(&b,"app",++now,true);
    assert(!b.card_ready && !b.card.recent_count);
    b.dialog=DIALOG_NONE;assert(update_game_card(&b,"app",++now,true) && !b.card_ready);
    fail=true;now += IZ_CARD_SETTLE_NS;
    assert(update_game_card(&b,"app",now,true) && b.card_ready && strstr(b.card_details.route,"Could not"));
    for (int i=0; i<1000; ++i) assert(!update_game_card(&b,"app",++now,true));
    assert(jobs==4 && joins==3 && closes==3);
    puts("Card navigation: 100 focus changes, 0 metadata jobs while navigating, 1 job after settling; warm revisit used RAM.");
}
