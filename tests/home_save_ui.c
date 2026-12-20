#include "home_save.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef uint64_t u64;
typedef enum { DIALOG_OPTIONS, DIALOG_HOME_COPY, DIALOG_SWITCH_SAVES, DIALOG_SAVE_HISTORY } Dialog;
enum { HidNpadButton_A=1, HidNpadButton_B=2, HidNpadButton_ZL=4, GAME_OPTION_SAVES=8 };
typedef struct {
    bool recovery_retry,options_from_layered,switch_saves_loading;
    unsigned game_option;
    Dialog dialog;
    u64 host_program_id;
    struct { u64 title_id; bool switch1; } options_game;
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
#include "home_save_menu.inc"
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
    puts("PASS Copy from HOME controls, startup failures, cancel, shutdown and review of verified slots");
}
