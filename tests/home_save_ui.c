#define BR_SAVE_ZIP 1
#define BR_SAVE_DAV 1
#include "home_save.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef uint64_t u64;
typedef enum { DIALOG_OPTIONS, DIALOG_HOME_COPY, DIALOG_SWITCH_SAVES, DIALOG_DIRECT_SLOT, DIALOG_SAVE_HISTORY, DIALOG_NONE } Dialog;
enum { HidNpadButton_A=1, HidNpadButton_B=2,HidNpadButton_X=8, HidNpadButton_ZL=4,HidNpadButton_ZR=16,HidNpadButton_L=32,HidNpadButton_R=64,HidNpadButton_Y=128,HidNpadButton_Minus=256, GAME_OPTION_SAVES=8 };
typedef struct {
    bool recovery_retry,options_from_layered,switch_saves_loading;
    unsigned game_option, direct_cursor;
    Dialog dialog;
    u64 host_program_id;
    struct { u64 title_id; bool switch1,nup,switch2_edition; } options_game;
} Browser;
typedef void (*Thread)(void *);
#define R_FAILED(rc) ((rc)!=0)
static unsigned fail, starts, closes, reads, refreshes, slot;
static IzSaveBackupResult outcome=IZ_SAVE_BACKUP_DONE;
static int threadCreate(Thread *t,Thread routine,void *arg,void *stack,size_t bytes,int prio,int cpu) {
    (void)arg;(void)stack;(void)prio;(void)cpu;
    assert(bytes>=0x40000);
    *t=routine;
    return fail==1;
}
static int threadStart(Thread *t) { assert(*t);starts++;return fail==2; }
static void threadWaitForExit(Thread *t) { if (*t) (*t)(NULL); *t=NULL; }
static void threadClose(Thread *t) { closes++; *t=NULL; }
static void open_saves(Browser *b) { refreshes++;b->dialog=DIALOG_SWITCH_SAVES; }
static void open_save_history_at(Browser *b,const char *self,unsigned n) {
    (void)self;
    assert(b->dialog==DIALOG_SWITCH_SAVES);
    slot=n;b->dialog=DIALOG_SAVE_HISTORY;
}
IzSaveBackupResult br_home_import(const char *self,IzSaveHistoryGame game,BrHomeSave *job) {
    assert(!strcmp(self,"self") && game.title==UINT64_C(0x0400000000001000) && game.host==4);
    reads++;
    if (atomic_load(&job->stop)) return IZ_SAVE_BACKUP_ERROR;
    job->slot=5;
    return outcome;
}
static unsigned copies;
IzSaveBackupResult br_folder_import(const char *self,IzSaveHistoryGame game,BrHomeSave *job,
                                    IzSaveFolder *f,unsigned index,bool review) {
    assert(!strcmp(self,"self") && game.title==UINT64_C(0x0400000000001000));
    if (review) *f=(IzSaveFolder){.title=game.title,.profiles=2,.index=index,.count=2,.slot=4,.digest="valid"};
    else { copies++; job->slot=f->slot; }
    return IZ_SAVE_BACKUP_DONE;
}
void br_batch_clear(BrBackupBatch *batch) { *batch=(BrBackupBatch){0}; }
IzSaveBackupResult br_batch_backup(const char *self,BrHomeSave *job,BrBackupBatch *batch,bool review) {
    if (review) batch->count=3;
    else batch->written=batch->count;
    return IZ_SAVE_BACKUP_DONE;
}
static unsigned leases,downloads;
static bool iz_network_acquire(void) { leases++;return true; }
static void iz_network_release(void) { assert(leases==1);leases--; }
static long gethostid(void) { return 1; }
static uint64_t randomGet64(void) { return 2; }
bool iz_download_export(IzSaveDownload *http,const IzSaveFolder *folder,const atomic_bool *stop) {
    assert(leases==1 && http->address==1 && http->token==2 && http->port==38618 && !folder->external);
    downloads++;
    return !atomic_load(stop);
}
static unsigned shares;
bool iz_share_export_usb(IzSaveDownload *http,const IzSaveFolder *folder,const atomic_bool *stop) {
    assert(!leases && !http->address && !folder->external);
    shares++;
    return !atomic_load(stop);
}
#include "home_save_menu.inc"
static unsigned uploads,queues;
static bool queued;
bool br_dav_queue_due(const char *self) { assert(!strcmp(self,"self")); return queued; }
static void notice(Browser *b,const char *msg) { assert(b && msg); }
const char *br_dav_queue(BrSaveDav *dav,bool online,const atomic_bool *stop) {
    assert(online && leases==1 && !strcmp(dav->self,"self") && !atomic_load(stop));
    queues++;
    return NULL;
}
bool br_dav_endpoint(BrSaveDav *dav) {
    strcpy(dav->endpoint,"https://localhost/backups/");
    return true;
}
static char dav_names[2][DAV_NAME_SIZE];
void br_dav_clear(BrSaveDav *dav) { dav->names=NULL; dav->count=0; dav->index=0; }
const char *br_dav_run(BrSaveDav *dav,BrDavAction action,uint64_t title,
                       IzSaveFolder *f,const atomic_bool *stop) {
    assert(leases==1 && title==UINT64_C(0x0400000000001000));
    if (atomic_load(stop)) return "Canceled";
    if (action==DAV_LIST) { dav->count=2;dav->names=dav_names; }
    else if (action==DAV_UPLOAD) { assert(f->digest[0]); uploads++; }
    else assert(action==DAV_FETCH && dav->index==1);
    return NULL;
}
#include "home_save_input.inc"
int main(void) {
    Browser b={.game_option=GAME_OPTION_SAVES,.host_program_id=4};
    assert(!home_available(&b));
    b.options_game.title_id=UINT64_C(0x0400000000001000);
    b.recovery_retry=true;assert(!home_available(&b));
    b.recovery_retry=false;
    assert(home_input(&b,"self",HidNpadButton_ZL));
    assert(b.dialog==DIALOG_HOME_COPY && home_ui.screen==HOME_REVIEW);
    assert(home_input(&b,"self",HidNpadButton_B) && b.dialog==DIALOG_OPTIONS && !starts && !reads);
    for (fail=1;fail<=2;fail++) {
        assert(home_input(&b,"self",HidNpadButton_ZL));
        assert(home_input(&b,"self",HidNpadButton_A) && home_ui.screen==HOME_RESULT);
        assert(!home_input(&b,"self",HidNpadButton_A) && !reads && !slot);
        assert(home_input(&b,"self",HidNpadButton_B));
    }
    fail=0;
    assert(closes==1);
    for (int step=0;step<4;step++) {
        b.dialog=DIALOG_SWITCH_SAVES;
        assert(home_input(&b,"self",HidNpadButton_ZL));
        assert(home_input(&b,"self",HidNpadButton_A));
        assert(!home_input(&b,"self",HidNpadButton_A) && home_ui.screen==HOME_RUNNING);
        if (!step) {
            assert(home_input(&b,"self",HidNpadButton_B) && atomic_load(&home_ui.job.stop));
        } else if (step==1) {
            finish_home_save();
            assert(atomic_load(&home_ui.job.stop) && home_ui.screen==HOME_IDLE);
            continue;
        } else outcome=step==2 ? IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED : IZ_SAVE_BACKUP_DONE;
        threadWaitForExit(&home_ui.thread);
        assert(home_input(&b,"self",HidNpadButton_A) && home_ui.screen==HOME_RESULT);
        if (step==3) {
            assert(home_input(&b,"self",HidNpadButton_A) && slot==5 && b.dialog==DIALOG_SAVE_HISTORY);
        } else {
            assert(!home_input(&b,"self",HidNpadButton_A) && !slot);
            assert(home_input(&b,"self",HidNpadButton_B) && b.dialog==DIALOG_SWITCH_SAVES);
        }
    }
    assert(reads==4 && closes==5 && refreshes==2);
    b.dialog=DIALOG_SWITCH_SAVES;
    b.options_game.title_id++;
    assert(!home_available(&b));
    b.options_game.nup=true;
    assert(!home_available(&b));
    b.options_game.switch2_edition=true;
    assert(home_available(&b));
    assert(home_input(&b,"self",HidNpadButton_ZR));
    assert(home_ui.game.title==UINT64_C(0x0400000000001000) && b.options_game.title_id==home_ui.game.title+1);
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",HidNpadButton_A) && home_ui.screen==HOME_REVIEW && !copies);
    assert(home_input(&b,"self",HidNpadButton_Minus) && home_ui.screen==HOME_DAV && !leases);
    assert(!home_input(&b,"self",HidNpadButton_ZR) && !leases);
    home_ui.dav.automatic=true;
    assert(home_input(&b,"self",HidNpadButton_ZR) && leases==1);
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && home_ui.screen==HOME_DAV && !leases && queues==1);
    fail=1;
    assert(home_input(&b,"self",HidNpadButton_X) && !leases && home_ui.screen==HOME_DAV);
    fail=0;
    assert(home_input(&b,"self",HidNpadButton_X) && leases==1);
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && home_ui.screen==HOME_DAV && !leases && uploads==1);
    assert(home_input(&b,"self",HidNpadButton_A) && leases==1);
    assert(home_input(&b,"self",HidNpadButton_B));
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && !leases && home_ui.screen==HOME_DAV && !home_ui.dav.count);
    assert(home_input(&b,"self",HidNpadButton_B) && home_ui.screen==HOME_REVIEW);
    // Restoring also works with no existing local export.
    home_ui.screen=HOME_RESULT;
    home_ui.result=IZ_SAVE_BACKUP_ERROR;
    assert(home_input(&b,"self",HidNpadButton_Minus) && home_ui.screen==HOME_DAV);
    assert(!home_input(&b,"self",HidNpadButton_X) && !leases);
    assert(home_input(&b,"self",HidNpadButton_A) && leases==1);
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && home_ui.dav.count==2 && !leases);
    assert(home_input(&b,"self",HidNpadButton_R) && home_ui.dav.index==1);
    assert(home_input(&b,"self",HidNpadButton_A) && leases==1);
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && !leases && home_ui.screen==HOME_REVIEW && !copies &&
           home_ui.folder.index==BR_HOME_NAMED_EXPORT);
    home_ui.folder.index=0;
    assert(home_input(&b,"self",HidNpadButton_X) && home_ui.downloading && leases==1);
    assert(home_input(&b,"self",HidNpadButton_B) && atomic_load(&home_ui.job.stop));
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && home_ui.screen==HOME_REVIEW && !leases && downloads==1);
    fail=1;
    assert(home_input(&b,"self",HidNpadButton_X) && !leases && home_ui.screen==HOME_REVIEW);
    fail=0;
    assert(home_input(&b,"self",HidNpadButton_X) && leases==1);
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && home_ui.screen==HOME_REVIEW && !leases && downloads==2);
    assert(home_input(&b,"self",HidNpadButton_ZL) && home_ui.usb_share && home_ui.downloading && !leases);
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && home_ui.screen==HOME_REVIEW && !leases && shares==1);
    home_ui.folder.external=true;
    assert(!home_input(&b,"self",HidNpadButton_ZL));
    home_ui.folder.external=false;
    assert(home_input(&b,"self",HidNpadButton_ZL) && home_ui.downloading);
    finish_home_save();
    assert(!home_ui.downloading && !leases && atomic_load(&home_ui.job.stop) && shares==2);
    assert(strstr(home_ui.http_note,"canceled"));
    assert(home_input(&b,"self",HidNpadButton_Y) && home_ui.user==1);
    assert(home_input(&b,"self",HidNpadButton_L));
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && home_ui.screen==HOME_REVIEW && home_ui.folder.index==1 && !copies);
    assert(home_input(&b,"self",HidNpadButton_A));
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && home_ui.screen==HOME_RESULT && copies==1);
    assert(home_input(&b,"self",HidNpadButton_A) && slot==4 && b.dialog==DIALOG_SAVE_HISTORY);
    b.dialog=DIALOG_HOME_COPY;
    home_ui.screen=HOME_RESULT;
    home_ui.folder.direct=true;
    assert(home_input(&b,"self",HidNpadButton_A) && b.direct_cursor==4 && b.dialog==DIALOG_DIRECT_SLOT);
    b.dialog=DIALOG_HOME_COPY;
    home_ui.parent=DIALOG_OPTIONS;
    home_ui.from_sd=false;
    home_ui.bulk=home_ui.reviewing=true;
    start_home_save("self");
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && home_ui.screen==HOME_REVIEW && home_ui.batch.count==3);
    assert(home_input(&b,"self",HidNpadButton_A));
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && home_ui.screen==HOME_RESULT && home_ui.batch.written==3);
    assert(home_input(&b,"self",HidNpadButton_B) && !home_ui.bulk && b.dialog==DIALOG_OPTIONS);
    // The UI can be closed after the worker completed but before normal input handling.
    b.dialog=DIALOG_SWITCH_SAVES;
    for (int finished=0;finished<2;finished++) {
        assert(home_input(&b,"self",HidNpadButton_ZR));
        threadWaitForExit(&home_ui.thread);
        assert(home_input(&b,"self",0) && home_ui.screen==HOME_REVIEW);
        assert(home_input(&b,"self",HidNpadButton_Minus));
        assert(home_input(&b,"self",HidNpadButton_A) && leases==1);
        if (finished) { threadWaitForExit(&home_ui.thread); assert(home_ui.dav.names); }
        close_home_save();
        assert(!leases && !home_ui.dav.names && !home_ui.dav_action && home_ui.screen==HOME_IDLE);
        b.dialog=DIALOG_SWITCH_SAVES;
    }
    b.dialog=DIALOG_NONE;
    assert(!start_direct_queue(&b,"self") && !leases);
    queued=true;
    assert(start_direct_queue(&b,"self") && leases==1 && b.dialog==DIALOG_HOME_COPY);
    threadWaitForExit(&home_ui.thread);
    assert(home_input(&b,"self",0) && !leases && b.dialog==DIALOG_NONE && queues==2);
    puts("PASS Direct WebDAV queue automatic launch, manual retry and worker release");
    puts("PASS close during WebDAV lookup and after a completed listing");
    puts("PASS SD export preflight, profile review, selecting other exports and opening verified slot");
    puts("PASS Copy from HOME controls, startup failures, cancel, shutdown and review of verified slots");
}
