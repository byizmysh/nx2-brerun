"""Exercise the production NUP dialog handler across retire, retry and Back."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
handler = (repo / "src/nup_prepare_ui.inc").read_text().split("static void nup_prepare_open_layered(", 1)[1]
handler = "static void nup_prepare_open_layered(" + handler
source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
typedef uint64_t u64;
typedef struct { bool present, verified; unsigned count; char path[512]; } IzNupOrphan;
typedef struct { bool finished,cancelled,romfs_mismatch; uint64_t done,total; char stage[80],error[160]; } IzLayeredProgress;
typedef struct { uint64_t title, bytes; int kind; } IzLayeredMetadata;
typedef struct { uint64_t title_id, bytes; char name[16]; bool nup,archive,switch1,needs_exefs,directory,loose,layered_only,switch2_edition; } Entry;
enum { DIALOG_NONE, DIALOG_OPTIONS, DIALOG_NUP_PREPARE, VIEW_FILES,
       HidNpadButton_A=1, HidNpadButton_B=2, HidNpadButton_X=4, HidNpadButton_Y=8, HidNpadButton_ZR=16,
       NUP_CHECK, NUP_START, NUP_RETIRE, NUP_VERIFY, NUP_REBUILD, DIALOG_NUP_PLAY };
enum { NUP_INTENT_MANAGE, NUP_INTENT_PLAY, NUP_INTENT_MODS, NUP_INTENT_SETTINGS };
enum { NUP_PLAY_DEFAULT, NUP_PLAY_SETTINGS, NUP_PLAY_PREPARED, NUP_PLAY_COUNT };
enum { GAME_OPTION_LAUNCH, GAME_OPTION_MODS };
enum { grid_up=32, grid_down=64 };
typedef struct { int unused; } Scan;
typedef struct {
    bool nup_checking,nup_starting,nup_retiring,nup_retired,nup_back_requested,nup_cancel_requested;
    bool nup_verifying,nup_verify_failed,nup_rebuildable,nup_rebuilding,nup_rebuild_confirm;
    bool nup_running,nup_finished,nup_success,nup_ready,nup_existing,nup_unready,nup_retirable,nup_free_known,transfer_refresh,show_all;
    atomic_bool nup_done,nup_stop;
    int nup_thread,dialog;
    char nup_source[512],nup_target[256],nup_checked_target[256],nup_retained[512],nup_message[640],path[512];
    uint64_t nup_needed,nup_free,nup_shown;
    IzNupOrphan nup_orphan;
    IzLayeredProgress nup_progress;
    Entry options_game, nup_entry;
    IzLayeredMetadata nup_metadata;
    unsigned game_option;
    unsigned nup_parent, nup_intent, nup_play_cursor;
    bool nup_layered_default,nup_custom,nup_play_error,nup_after_prepare,nup_host_unavailable,nup_check_retry;
} Browser;
static int action, prepares, layered, mods_opened, direct, canceled, opened_files;
static bool saved_layered,custom_launch,pref_read_error, pending_recovery;
static bool published_pending, work_left, work_check_failed, damaged;
static IzLayeredProgress outcome;
static bool nup_prepare_begin(Browser *b,unsigned task) {
    action=task;
    b->nup_checking=task==NUP_CHECK;
    b->nup_verifying=task==NUP_VERIFY;
    b->nup_starting=task==NUP_START||b->nup_verifying;
    b->nup_retiring=task==NUP_RETIRE;
    b->nup_message[0]=0;
    atomic_store(&b->nup_done,true);
    if(task==NUP_RETIRE){b->nup_retired=true;strcpy(b->nup_retained,"sdmc:/nx2/games/.brerun-nup-recovered-a");}
    if(task==NUP_START)++prepares;
    return true;
}
static void threadWaitForExit(int *thread){(void)thread;}
static void threadClose(int *thread){(void)thread;}
static void appletSetAutoSleepDisabled(bool off){(void)off;}
static void iz_layered_cancel(void){++canceled;}
static void iz_layered_poll(IzLayeredProgress *p){*p=outcome;}
static void iz_layered_clear(void){}
static bool iz_layered_romfs_blocked(const char *p){(void)p;return damaged;}
static bool iz_layered_incomplete_preparation(const char *p){(void)p;return published_pending;}
static bool iz_layered_recoverable_nup(const char *a,const char *b,uint64_t t){(void)a;(void)b;(void)t;return published_pending;}
static bool iz_layered_nup_orphan(const char *p,IzNupOrphan *o){(void)p;*o=(IzNupOrphan){.present=work_left};return !work_check_failed;}
static int settings_opened;
static void open_layered(Browser *b,const char *s,const char *path,const Entry *game,bool settings_only){
    (void)s;
    assert(game->loose && game->layered_only && !game->nup && !game->switch1 && path == b->nup_target);
    if (!settings_only) ++layered;
    else if (b->game_option == GAME_OPTION_MODS) ++mods_opened;
    else {
        assert(b->game_option == GAME_OPTION_LAUNCH && b->dialog == DIALOG_NUP_PLAY);
        assert(game->title_id == 42 && game->switch2_edition);
        ++settings_opened;
    }
}
static void queue_direct(Browser *b,const char *s,const char *p,u64 title,const u64 *u) {
    (void)b;(void)s;(void)title;(void)u;assert(*p);++direct;
}
static void open_nup_prepare(Browser *b,unsigned intent) { b->nup_intent=intent; b->dialog=DIALOG_NUP_PREPARE; }
static bool iz_read_nup_launch(const char *s,u64 title,bool *enabled,bool *custom) {
    (void)s;(void)title;*custom=custom_launch;*enabled=saved_layered;return !pref_read_error;
}
static bool iz_reset_nup_launch(const char *s,u64 title) {
    (void)s;(void)title;custom_launch=saved_layered=false;return true;
}
static bool iz_set_game_layered_launch(const char *s,u64 title,bool enabled) {
    (void)s;(void)title;saved_layered=enabled;custom_launch=true;return true;
}
static void notice(Browser *b,const char *s){(void)b;assert(pending_recovery && strstr(s,"recovery"));}
static bool lfs_in_place(void){return pending_recovery;}
static bool lfs_language_pending(void){return false;}
static bool iz_return_pending(void){return false;}
static void switch_view(Browser *b,Scan *s,int view){(void)b;(void)s;assert(view==VIEW_FILES);++opened_files;}
''' + handler + r'''
int main(void) {
    Browser b={.nup_parent=DIALOG_OPTIONS}; Scan scan={0};
    b.dialog=DIALOG_NUP_PREPARE;
    strcpy(b.nup_source,"sdmc:/Games/a.nup");
    strcpy(b.nup_target,"sdmc:/nx2/games/a");
    b.nup_orphan=(IzNupOrphan){.present=true,.verified=false,.count=1};
    strcpy(b.nup_orphan.path,"sdmc:/nx2/games/.unpacking-nup-a");
    assert(!update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && !action);
    b.nup_orphan.verified=true;b.nup_orphan.count=2;
    assert(!update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && !action);
    b.nup_orphan.count=1;
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && action==NUP_RETIRE);
    assert(update_nup_prepare(&b,&scan,"self",0) && action==NUP_CHECK);
    assert(b.nup_retained[0] && !b.nup_orphan.present && !b.nup_ready);
    assert(update_nup_prepare(&b,&scan,"self",0) && b.nup_ready);
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && prepares==1);
    assert(update_nup_prepare(&b,&scan,"self",0) && b.nup_running);
    b.nup_running=false;b.nup_starting=false;b.nup_ready=false;
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_X) && opened_files==1);
    assert(!strcmp(b.path,"sdmc:/nx2/games") && b.show_all);
    b.dialog=DIALOG_NUP_PREPARE;b.nup_retained[0]=0;
    b.nup_orphan=(IzNupOrphan){.present=true,.verified=true,.count=1};
    strcpy(b.nup_orphan.path,"sdmc:/nx2/games/.unpacking-nup-b");
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && action==NUP_RETIRE);
    atomic_store(&b.nup_done,false);
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_B) && b.nup_back_requested && !b.nup_cancel_requested);
    assert(canceled==0);
    atomic_store(&b.nup_done,true);
    assert(update_nup_prepare(&b,&scan,"self",0) && b.dialog==DIALOG_OPTIONS);
    assert(action==NUP_RETIRE && !layered);
    b.dialog=DIALOG_NUP_PREPARE;b.nup_retained[0]=0;b.nup_orphan=(IzNupOrphan){0};
    b.nup_unready=b.nup_retirable=true;
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_X) && opened_files==2);
    assert(!strcmp(b.path,"sdmc:/nx2/games"));
    b.dialog=DIALOG_NUP_PREPARE;
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && action==NUP_START);
    assert(b.nup_unready && b.nup_starting && !b.nup_retiring);
    strcpy(b.nup_message,"Interrupted files changed");
    assert(update_nup_prepare(&b,&scan,"self",0) && b.nup_unready && !b.nup_ready);
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_ZR) && action==NUP_RETIRE);
    assert(update_nup_prepare(&b,&scan,"self",0) && action==NUP_CHECK && !b.nup_unready);
    b.dialog=DIALOG_NUP_PREPARE;b.nup_unready=b.nup_retirable=true;b.nup_retiring=true;b.nup_retired=false;
    strcpy(b.nup_retained,"sdmc:/nx2/games/.brerun-nup-incomplete-a");
    published_pending=false;atomic_store(&b.nup_done,true);
    assert(update_nup_prepare(&b,&scan,"self",0) && !b.nup_unready);
    assert(!update_nup_prepare(&b,&scan,"self",HidNpadButton_A));
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_X) && opened_files==3);
    b.dialog=DIALOG_NUP_PREPARE;b.nup_retained[0]=0;b.nup_unready=true;b.nup_retirable=false;
    const int previous_action=action;
    assert(!update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && action==previous_action);
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_X) && opened_files==4);
    // Back arrives before the starting worker publishes its outcome.
    for (unsigned result=0; result<5; ++result) {
        b=(Browser){.nup_parent=DIALOG_OPTIONS,.dialog=DIALOG_NUP_PREPARE,.nup_starting=true};
        atomic_init(&b.nup_done,false);outcome=(IzLayeredProgress){0};
        assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_B) && b.nup_back_requested);
        if (!result) strcpy(b.nup_message,"Not enough free space to prepare the NUP.");
        atomic_store(&b.nup_done,true);
        assert(update_nup_prepare(&b,&scan,"self",0));
        if (result) {
            assert(b.nup_running && b.nup_back_requested);
            outcome.finished=true;
            outcome.cancelled=result>=2;
            work_left=result==3; work_check_failed=result==4;
            strcpy(outcome.error,outcome.cancelled ? "Preparation cancelled." : "Could not read the source NUP.");
            assert(update_nup_prepare(&b,&scan,"self",0));
        }
        assert(b.dialog==(result==2 ? DIALOG_OPTIONS : DIALOG_NUP_PREPARE));
        assert(!b.nup_back_requested && !b.nup_cancel_requested);
        if (b.dialog==DIALOG_NUP_PREPARE) {
            assert(b.nup_message[0] && (result!=3 || b.nup_orphan.present));
            if (result==4) assert(strstr(b.nup_message,"Could not check for unfinished files"));
            assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_B) && b.dialog==DIALOG_OPTIONS);
        }
    }
    b = (Browser){.nup_parent=DIALOG_OPTIONS,.dialog=DIALOG_NUP_PREPARE, .nup_checking=true};
    atomic_init(&b.nup_done,false); atomic_init(&b.nup_stop,false);
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_B) && atomic_load(&b.nup_stop));
    strcpy(b.nup_message,"NUP check cancelled.");
    atomic_store(&b.nup_done,true);
    assert(update_nup_prepare(&b,&scan,"self",0) && b.dialog==DIALOG_OPTIONS);
    b = (Browser){.nup_parent=DIALOG_OPTIONS,.dialog=DIALOG_NUP_PREPARE, .nup_existing=true};
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_ZR) && action==NUP_VERIFY);
    assert(update_nup_prepare(&b,&scan,"self",0) && b.nup_running);
    outcome=(IzLayeredProgress){.finished=true};
    assert(update_nup_prepare(&b,&scan,"self",0) && !b.nup_verify_failed);
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && layered==1);
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_ZR) && action==NUP_VERIFY);
    assert(update_nup_prepare(&b,&scan,"self",0) && b.nup_running);
    outcome=(IzLayeredProgress){.finished=true,.romfs_mismatch=true};
    strcpy(outcome.error,"The prepared RomFS differs.");
    damaged=true;
    assert(update_nup_prepare(&b,&scan,"self",0) && b.nup_verify_failed && !b.nup_verifying);
    assert(!update_nup_prepare(&b,&scan,"self",HidNpadButton_ZR));
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && b.nup_rebuild_confirm && layered==1);
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_B) && !b.nup_rebuild_confirm);
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && b.nup_rebuild_confirm);
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && action==NUP_REBUILD && layered==1);
    b=(Browser){.nup_parent=DIALOG_NUP_PLAY,.dialog=DIALOG_NUP_PREPARE,.nup_intent=NUP_INTENT_PLAY,.nup_ready=true};
    strcpy(b.nup_source,"sdmc:/a.nup");
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && action==NUP_START);
    assert(update_nup_prepare(&b,&scan,"self",0) && b.nup_running);
    outcome=(IzLayeredProgress){.finished=true};
    assert(update_nup_prepare(&b,&scan,"self",0) && b.nup_checking && b.nup_after_prepare && layered==1);
    b.nup_existing=true;
    strcpy(b.nup_message,"Ready");
    assert(update_nup_prepare(&b,&scan,"self",0) && b.nup_success && b.transfer_refresh && layered==2);
    pending_recovery=true;
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_Y) && direct==0);
    pending_recovery=false;
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_Y) && direct==1);
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_B) && b.dialog==DIALOG_NUP_PLAY);
    b=(Browser){.nup_parent=DIALOG_OPTIONS,.dialog=DIALOG_NUP_PREPARE,.nup_intent=NUP_INTENT_MODS,.nup_checking=true,.nup_existing=true};
    atomic_init(&b.nup_done,true);
    strcpy(b.nup_message,"Ready");
    assert(update_nup_prepare(&b,&scan,"self",0) && mods_opened==1 && layered==2 && !saved_layered);
    b.options_game.title_id=UINT64_C(0x0100000000001000);
    open_nup_play(&b,"self");
    assert(b.nup_play_cursor==NUP_PLAY_SETTINGS && b.nup_layered_default && !b.nup_play_error);
    assert(!update_nup_play(&b,"self",grid_up) && b.nup_play_cursor==NUP_PLAY_SETTINGS);
    assert(update_nup_play(&b,"self",grid_down) && b.nup_play_cursor==NUP_PLAY_PREPARED);
    assert(update_nup_play(&b,"self",HidNpadButton_B) && !saved_layered);
    b.options_game.title_id=0;
    open_nup_play(&b,"self");
    assert(b.nup_play_cursor==NUP_PLAY_DEFAULT && !b.nup_play_error && !saved_layered);
    assert(update_nup_play(&b,"self",HidNpadButton_B) && b.dialog==DIALOG_OPTIONS && !saved_layered);
    open_nup_play(&b,"self");
    b.nup_play_cursor=NUP_PLAY_DEFAULT;
    assert(update_nup_play(&b,"self",HidNpadButton_A) && saved_layered && b.nup_layered_default);
    pref_read_error=true;
    assert(update_nup_play(&b,"self",HidNpadButton_A) && b.nup_play_error && saved_layered);
    pref_read_error=false;
    assert(update_nup_play(&b,"self",HidNpadButton_A) && saved_layered && !b.nup_play_error);
    assert(update_nup_play(&b,"self",HidNpadButton_A) && !saved_layered);
    assert(b.nup_custom && update_nup_play(&b,"self",HidNpadButton_Y) && !b.nup_custom);
    b.nup_play_cursor=NUP_PLAY_SETTINGS;
    b.nup_metadata=(IzLayeredMetadata){.kind=3,.title=42};
    b.nup_parent=DIALOG_NUP_PLAY;
    b.game_option=GAME_OPTION_MODS;
    assert(update_nup_play(&b,"self",HidNpadButton_A) && b.nup_intent==NUP_INTENT_SETTINGS);
    b.nup_checking=b.nup_existing=true;
    assert(update_nup_prepare(&b,&scan,"self",0) && settings_opened==1 && b.game_option==GAME_OPTION_MODS);
    assert(layered==2 && !saved_layered && mods_opened==1 && direct==1);
    b.nup_checking=true;
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_B) && settings_opened==1 && layered==2);
    puts("NUP dialog retirement, preflight retry, verification, read-only gate and Back passed");
}
'''
with tempfile.TemporaryDirectory(prefix="brerun-nup-retire-ui-") as temp:
    runner = Path(temp) / "runner.c"
    runner.write_text(source)
    binary = Path(temp) / "runner"
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", str(runner), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
