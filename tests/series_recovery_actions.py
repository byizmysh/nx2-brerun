"""Exercise the error-screen action dispatch with the actual retained game and slot."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
actions = (repo / 'src/layered/input.inc').read_text()
browser = (repo / 'src/browser.c').read_text()

def function(source, name):
    start = source.index(name)
    return source[start:source.index('\n}', start) + 2] + '\n'

code = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "layered/session.h"
typedef uint64_t u64;
typedef struct { uint64_t title_id; bool switch1,nup,switch2_edition; char name[256],title[128]; } Entry;
typedef struct { IzLayeredSession layered; Entry layered_entry,options_game;
    Entry nup_entry;
    char nup_source[512], nup_target[512];
    int layered_parent, nup_intent;
    bool layered_recovery_tools, options_from_layered, diagnostic_ok;
    char diagnostic_nup[512]; const char* diagnostic_status; int diagnostic,dialog; unsigned history_slot; } Browser;
enum { HidNpadButton_A=1,HidNpadButton_R=2,HidNpadButton_ZL=4,HidNpadButton_ZR=8,HidNpadButton_L=16,
       HidNpadButton_X=32,HidNpadButton_Y=64,DIAG_SUPPORT=21,DIAG_PREPARE,DIALOG_LAYERED,DIALOG_SAVE_HISTORY,DIALOG_DIAGNOSTICS,DIALOG_NUP_PREPARE,NUP_INTENT_PLAY };
static unsigned refreshes, picks, checks, direct;
static void nup_play_direct_once(Browser *b,const char *self) { assert(b->nup_source[0] && *self); ++direct; }
static void open_diagnostics(Browser *b,bool game) { assert(game); b->dialog=DIALOG_DIAGNOSTICS; }
static bool update_diagnostics(Browser *b,const char *self,u64 keys) {
    assert(!strcmp(self,"app") && keys==HidNpadButton_A && b->layered_recovery_tools); ++checks;return true;
}
static void open_save_history_at(Browser *b,const char *self,unsigned slot) {
    assert(!strcmp(self,"app") && !slot);
    b->dialog=DIALOG_SAVE_HISTORY; b->history_slot=slot; ++refreshes;
}
static void choose_another_donor(Browser *b,const char *self,const char *why) {
    assert(!strcmp(self,"app") && *why && !b->layered.fallback_donor && !b->layered.preview_ready); ++picks;
}
void iz_layered_show(IzLayeredSession *l,IzLayeredScreen screen) { l->screen=screen; }
static const char *view_path(const Browser *b) { (void)b;return "other-folder/"; }
static bool join_path(char *out,const char *base,const char *name) { return snprintf(out,512,"%s%s",base,name)<512; }
static const char* receipt_path;
static bool expected_match;
static int nup_checks;
bool iz_layered_source_nup(const char *folder,uint64_t id,char *out,size_t cap) {
    assert(!strcmp(folder,"sdmc:/switch/nx2-brerun/games/0400000000010000") && id==99);
    return receipt_path && snprintf(out,cap,"%s",receipt_path) < (int)cap;
}
static void start_image_check(Browser *b,const char *source,uint64_t id,bool full) {
    assert(full==(nup_checks==1));
    assert(!strcmp(source,"sdmc:/Games/source.nup") && id==99);
    ++nup_checks;
    b->diagnostic_ok=expected_match;
    if (!expected_match) b->diagnostic_status="Different game";
}
'''
code += function(actions, 'static Entry layered_game(')
code += function(actions, 'static void layered_end_clean(IzLayeredSession *l) {')
code += function(actions, 'static void layered_launch_error(IzLayeredSession *l) {')
code += function(browser, 'static inline bool switch1_nup(')
code += function(browser, 'static bool layered_error_can_play_direct(')
code += function(actions, 'static bool layered_recovery_action(')
code += function(browser, 'static bool return_from_recovery_tool(')
code += function(browser, 'static bool diagnostic_image_path(')
code += function(browser, 'static void check_diagnostic_source(')
code += r'''
int main(void) {
    Browser b={0}; IzLayeredSession *l=&b.layered;const char *app="app";char path[512];
    strcpy(b.layered_entry.name,"Archive.nsz");b.layered_entry.switch1=true;b.layered_entry.title_id=55;
    l->id=99;strcpy(l->name,"Chosen game");strcpy(l->path,"sdmc:/actual/Archive.nsz");l->support.usable=1;l->nsz=true;
    l->screen=IZ_LFS_SETTINGS;
    l->nsz=false;
    l->prepared_switch2=true;
    l->preview.donor_memory_error=1;
    layered_launch_error(l);
    assert(l->screen==IZ_LFS_DONOR_ERROR);
    l->preview.content_changed=1;
    layered_launch_error(l);
    assert(l->screen==IZ_LFS_GAME_ERROR);
    l->preview=(LfsPreview){0};
    l->prepared_switch2=false;
    l->nsz=true;
    l->screen=IZ_LFS_DONOR_ERROR;l->fallback_donor=44;
    assert(layered_recovery_action(&b,app,HidNpadButton_R) && checks==1 && b.diagnostic==DIAG_PREPARE);
    assert(b.options_game.title_id==99 && b.options_game.switch1 && !strcmp(b.options_game.title,"Chosen game") && !l->fallback_donor);
    assert(diagnostic_image_path(&b,&b.options_game,path) && !strcmp(path,l->path));
    assert(return_from_recovery_tool(&b) && b.dialog==DIALOG_LAYERED && !b.layered_recovery_tools && l->screen==IZ_LFS_DONOR_ERROR);
    assert(diagnostic_image_path(&b,&b.options_game,path) && !strcmp(path,"other-folder/Archive.nsz"));
    b.options_from_layered=true;
    strcpy(l->path,"sdmc:/switch/nx2-brerun/games/0400000000010000");
    assert(diagnostic_image_path(&b,&b.options_game,path) && !strcmp(path,l->path));
    receipt_path="sdmc:/Games/source.nup";strcpy(b.diagnostic_nup,receipt_path);
    expected_match=true;
    check_diagnostic_source(&b,false);assert(b.diagnostic_ok && nup_checks==1);
    expected_match=false;
    check_diagnostic_source(&b,true);assert(!b.diagnostic_ok && nup_checks==2 && !strcmp(b.diagnostic_status,"Different game"));
    receipt_path="sdmc:/Games/other.nup";
    check_diagnostic_source(&b,false);assert(!b.diagnostic_ok && !b.diagnostic_nup[0] && nup_checks==2);
    strcpy(b.diagnostic_nup,"sdmc:/Games/source.nup");receipt_path=NULL;
    check_diagnostic_source(&b,false);assert(!b.diagnostic_ok && !b.diagnostic_nup[0] && nup_checks==2);
    b.options_from_layered=false;
    assert(!return_from_recovery_tool(&b));
    l->profile_slot=7; l->settings.slot=2;
    assert(layered_recovery_action(&b,app,HidNpadButton_ZL) && !b.history_slot && refreshes==1);
    assert(return_from_recovery_tool(&b));
    l->preview.self=true;l->settings.self_slot=3;
    assert(layered_recovery_action(&b,app,HidNpadButton_ZL) && !b.history_slot && refreshes==2);
    assert(return_from_recovery_tool(&b));l->preview.self=false;
    strcpy(l->folder,l->path);
    l->preview.content_changed=1;
    assert(!layered_recovery_action(&b,app,HidNpadButton_ZR));
    assert(!layered_recovery_action(&b,app,HidNpadButton_Y));
    b.layered_parent=DIALOG_NUP_PREPARE;b.nup_intent=NUP_INTENT_PLAY;b.nup_entry.title_id=l->id;
    strcpy(b.nup_source,"sdmc:/Games/source.nup");strcpy(b.nup_target,l->path);
    assert(layered_recovery_action(&b,app,HidNpadButton_Y) && direct==1);
    l->preview.content_changed=0;
    l->fallback_donor=44;l->preview_ready=l->bits_ok=l->services_ok=true;
    assert(layered_recovery_action(&b,app,HidNpadButton_ZR) && l->screen==IZ_LFS_CLEAN_CONFIRM && !l->clean_once);
    assert(!l->fallback_donor && !l->preview_ready && !l->bits_ok && !l->services_ok && l->profile_slot==7 && l->settings.slot==2);
    l->screen=IZ_LFS_CONFIRM_ROUTE; l->fallback_donor=44;strcpy(l->preview.save_reason,"Unavailable");
    assert(!layered_recovery_action(&b,app,HidNpadButton_X) && !layered_recovery_action(&b,app,HidNpadButton_A));
    assert(!layered_recovery_action(&b,app,HidNpadButton_ZR));
    assert(layered_recovery_action(&b,app,HidNpadButton_R) && checks==2 && b.diagnostic==DIAG_SUPPORT);
    assert(return_from_recovery_tool(&b));
    assert(layered_recovery_action(&b,app,HidNpadButton_L) && picks==1);
    l->screen=IZ_LFS_GAME_ERROR;l->id=0;l->path[0]=l->folder[0]=0;
    assert(!layered_recovery_action(&b,app,HidNpadButton_ZL) && !layered_recovery_action(&b,app,HidNpadButton_R) && !layered_recovery_action(&b,app,HidNpadButton_ZR));
    l->screen=IZ_LFS_MESSAGE;
    assert(!layered_recovery_action(&b,app,HidNpadButton_R));
    return 0;
}
'''
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    source = root / 'recovery.c'
    exe = root / 'test'
    source.write_text(code)
    subprocess.run(['cc','-std=c17','-Wall','-Wextra','-Werror','-Isrc',str(source),'-o',str(exe)],cwd=repo,check=True)
    subprocess.run([exe], check=True)
print('Recovery actions keep the failing file, game and slot, preserve manual approvals and return to the same error.')

with tempfile.TemporaryDirectory() as test_dir:
    test = Path(test_dir) / 'image-check'
    subprocess.run(['cc','-std=gnu17','-Wall','-Werror','-Isrc','-ffunction-sections','-Wl,--gc-sections',
                    '-no-pie','-fsanitize=address,undefined','tests/image_check.c','src/diagnostic_log.c','-o',test],
                   cwd=repo, check=True)
    subprocess.run([test], check=True)
    print('PASS NUP check worker startup, failure, cancellation, join and report')

with tempfile.TemporaryDirectory() as temp:
    exe = Path(temp)/"details"
    subprocess.run(["cc","-std=c17","-Wall","-Wextra","-Werror","-Isrc","-no-pie","-fsanitize=address,undefined",
                    "tests/recovery_details.c","-o",exe],cwd=repo,check=True)
    subprocess.run([exe],check=True)
