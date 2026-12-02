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
    uint64_t generation,request_generation,host_id; const char *self;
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
    Entry games[]={{.title_id=1,.name="a"},{.title_id=2,.name="b"}};
    Browser b={.count=2,.library=true,.items=games};
    assert(update_game_card(&b,"app") && jobs==1 && !b.card_ready);
    for(int i=0;i<1000;++i) assert(!update_game_card(&b,"app"));
    b.selected=1;assert(update_game_card(&b,"app") && jobs==1);
    pending(job);update_game_card(&b,"app");assert(jobs==2 && !b.card_ready && joins==1 && stopped_dates==1);
    CardWorker *work=job;
    strcpy(work->result.route,"Reading files for Game 2");
    atomic_store(&work->basics_ready,true);
    assert(update_game_card(&b,"app") && b.card_ready && !strcmp(b.card_details.route,"Reading files for Game 2"));
    pending(job);assert(update_game_card(&b,"app") && b.card_ready && !strcmp(b.card_details.route,"Game 2"));
    assert(b.card_details.times.modified.when==2);
    for(int i=0;i<1000;++i) assert(!update_game_card(&b,"app"));
    assert(reads==2 && jobs==2);
    b.dialog=DIALOG_SETTINGS;update_game_card(&b,"app");assert(!b.card_ready);
    b.dialog=DIALOG_NONE;assert(update_game_card(&b,"app") && jobs==3);
    b.selected=0;update_game_card(&b,"app");
    b.selected=1;update_game_card(&b,"app");pending(job);update_game_card(&b,"app");
    assert(!b.card_ready && jobs==4);
    pending(job);update_game_card(&b,"app");assert(b.card_ready && joins==4 && closes==4);
    b.library=false;update_game_card(&b,"app");assert(!b.card_ready);
    b.library=true;fail=true;update_game_card(&b,"app");assert(b.card_ready && strstr(b.card_details.route,"Could not"));
    for(int i=0;i<1000;++i) assert(!update_game_card(&b,"app"));
    assert(jobs==5);
}
