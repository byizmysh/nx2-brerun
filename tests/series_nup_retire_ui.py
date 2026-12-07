"""Exercise the production NUP dialog handler across retire, retry and Back."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
handler = (repo / "src/nup_prepare_ui.inc").read_text().split("static bool update_nup_prepare(", 1)[1]
handler = "static bool update_nup_prepare(" + handler
source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
typedef uint64_t u64;
typedef struct { bool present, verified; unsigned count; char path[512]; } IzNupOrphan;
typedef struct { bool finished,cancelled; uint64_t done,total; char stage[80],error[160]; } IzLayeredProgress;
typedef struct { uint64_t title; } IzLayeredMetadata;
typedef struct { uint64_t title_id; } Entry;
enum { DIALOG_NONE, DIALOG_OPTIONS, DIALOG_NUP_PREPARE, VIEW_FILES,
       HidNpadButton_A=1, HidNpadButton_B=2, HidNpadButton_X=4, HidNpadButton_Y=8,
       NUP_CHECK, NUP_START, NUP_RETIRE };
typedef struct { int unused; } Scan;
typedef struct {
    bool nup_checking,nup_starting,nup_retiring,nup_retired,nup_back_requested,nup_cancel_requested;
    bool nup_running,nup_finished,nup_success,nup_ready,nup_existing,nup_unready,nup_retirable,nup_free_known,transfer_refresh,show_all;
    atomic_bool nup_done;
    int nup_thread,dialog;
    char nup_source[512],nup_target[256],nup_retained[512],nup_message[640],path[512];
    uint64_t nup_needed,nup_free,nup_shown;
    IzNupOrphan nup_orphan;
    IzLayeredProgress nup_progress;
    Entry options_game;
} Browser;
static int action, prepares, layered, canceled, opened_files;
static bool published_pending, work_left, work_check_failed;
static IzLayeredProgress outcome;
static bool nup_prepare_begin(Browser *b,unsigned task) {
    action=task;
    b->nup_checking=task==NUP_CHECK;
    b->nup_starting=task==NUP_START;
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
static bool iz_layered_folder(const char *p,IzLayeredMetadata *m){(void)p;(void)m;return false;}
static bool iz_layered_incomplete_preparation(const char *p){(void)p;return published_pending;}
static bool iz_layered_recoverable_nup(const char *a,const char *b,uint64_t t){(void)a;(void)b;(void)t;return published_pending;}
static bool iz_layered_nup_orphan(const char *p,IzNupOrphan *o){(void)p;*o=(IzNupOrphan){.present=work_left};return !work_check_failed;}
static void nup_prepare_open_layered(Browser *b,const char *s,bool mods){(void)b;(void)s;(void)mods;++layered;}
static void switch_view(Browser *b,Scan *s,int view){(void)b;(void)s;assert(view==VIEW_FILES);++opened_files;}
''' + handler + r'''
int main(void) {
    Browser b={0}; Scan scan={0};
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
    assert(update_nup_prepare(&b,&scan,"self",HidNpadButton_A) && action==NUP_RETIRE);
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
        b=(Browser){.dialog=DIALOG_NUP_PREPARE,.nup_starting=true};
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
    puts("NUP dialog retirement, preflight retry, read-only gate and Back passed");
}
'''
with tempfile.TemporaryDirectory(prefix="brerun-nup-retire-ui-") as temp:
    runner = Path(temp) / "runner.c"
    runner.write_text(source)
    binary = Path(temp) / "runner"
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", str(runner), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
