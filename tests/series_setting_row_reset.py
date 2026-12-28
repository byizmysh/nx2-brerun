"""Exercise the actual Game settings input and default values for individual rows."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
browser = (repo / 'src/browser.c').read_text()

def function(signature):
    start = browser.index(signature)
    return browser[start:browser.index('\n}', start) + 2] + '\n'

code = r'''
#include <assert.h>
#include <stdbool.h>
#include <string.h>
#include "settings.h"
typedef uint64_t u64;
typedef struct { bool switch1,layered_only,nup,loose; uint64_t title_id; unsigned package_version; } Entry;
static bool card_key_equal(const Entry *a,const Entry *b){return a->title_id==b->title_id;}
typedef struct {
    Entry options_game; IzGameSettings settings,original_settings; IzLibrarySettings original_global_settings;
    struct {bool wanted; Entry key;} card; bool card_ready; struct {uint64_t active_revision;} card_details; BrRun last_run; bool show_run, show_stream; uint64_t host_program_id;
    uint64_t game_settings_title;
    unsigned game_setting,requested_room,perf_cursor,dialog,settings_return;
    bool settings_discard,settings_error,settings_exit,exit_requested;
} Browser;
static void forget_card(void *card,const Entry *game) {assert(game); (void)card;}
enum { HidNpadButton_ZR=4096,HidNpadButton_A=1,HidNpadButton_B=2,HidNpadButton_X=4,HidNpadButton_Up=8,HidNpadButton_Down=16,
       HidNpadButton_StickLUp=32,HidNpadButton_StickLDown=64,HidNpadButton_Y=128,HidNpadButton_Left=256,HidNpadButton_Right=512,HidNpadButton_L=1024,HidNpadButton_R=2048 };
enum { DIALOG_SETTINGS,DIALOG_OPTIONS,DIALOG_ROOM,DIALOG_EXEFS,DIALOG_REPORTED_MEMORY,DIALOG_PERFORMANCE,DIALOG_LANGUAGE,
       DIALOG_CONFIRM_SETTINGS,LAYERED_SAVE_SWITCH_SETTINGS };
static bool switch1_can_direct(const Entry *e) {return e->switch1;}
static unsigned saves;
static bool fail;
static bool save_settings(const char *self,uint64_t id,bool switch1,const IzGameSettings *settings) {
    (void)self;(void)id;assert(!switch1 && settings->direct_slot==8);++saves;return !fail;
}
#define iz_save_game_settings save_settings
static void start_layered_work(Browser *b,const char *self,int action) {(void)b;(void)self;(void)action;}
static void edit_language(IzGameLanguage *l,unsigned count,u64 keys) {(void)l;(void)count;(void)keys;}
static void edit_memory(Browser *b,u64 keys) {(void)b;(void)keys;}
'''
a = browser.index('enum { GAME_SETTING_LANGUAGE')
code += browser[a:browser.index(';', a) + 1] + '\n'
for signature in ('static unsigned br_suggest(', 'static bool game_setting_visible(', 'static bool settings_dirty(',
                  'static unsigned min_room_for_settings(', 'static void confirm_game_settings(',
                  'static void reset_game_setting(', 'static void finish_game_settings(', 'static void update_game_settings('):
    code += function(signature)
code += r'''
static void press(Browser *b, unsigned keys) {update_game_settings(b,"app",keys);}
static void reset(Browser *b,unsigned row) {b->game_setting=row;press(b,HidNpadButton_Y);}
int main(void) {
    Browser b={.game_settings_title=IZ_SPORTS_RESORT_TITLE_ID,.options_game={.nup=true}};
    b.settings=(IzGameSettings){.learned={true,8192,7,6400},.room=1024,.exefs_budget=800,
        .reported_mib=8192,.direct_slot=8,.language=IZ_LANGUAGE_RUSSIAN,.native_nvn=true,.dlc_enabled=false};
    b.original_settings=b.settings;b.requested_room=1024;
    b.dialog=DIALOG_LANGUAGE;
    press(&b,HidNpadButton_Y);assert(b.settings.language==IZ_LANGUAGE_DEFAULT && b.settings.reported_mib==8192);
    press(&b,HidNpadButton_B);assert(b.dialog==DIALOG_CONFIRM_SETTINGS && !saves);
    press(&b,HidNpadButton_B);assert(b.dialog==DIALOG_LANGUAGE && b.settings.language==IZ_LANGUAGE_DEFAULT);
    press(&b,HidNpadButton_B);press(&b,HidNpadButton_Down);press(&b,HidNpadButton_A);
    assert(b.dialog==DIALOG_OPTIONS && !saves && b.settings.language==IZ_LANGUAGE_RUSSIAN);
    b.dialog=DIALOG_LANGUAGE;press(&b,HidNpadButton_B);assert(b.dialog==DIALOG_OPTIONS && !saves);
    b.dialog=DIALOG_LANGUAGE;press(&b,HidNpadButton_Y);press(&b,HidNpadButton_A);
    assert(b.dialog==DIALOG_OPTIONS && saves==1 && b.settings.language==IZ_LANGUAGE_DEFAULT);
    b.settings=b.original_settings;saves=0;b.dialog=DIALOG_SETTINGS;
    b.original_global_settings.in_game_menu=true;
    b.game_setting=GAME_SETTING_HUD;press(&b,HidNpadButton_Up);assert(b.game_setting==GAME_SETTING_MENU);
    press(&b,HidNpadButton_Up);assert(b.game_setting==GAME_SETTING_MENU);
    press(&b,HidNpadButton_A);assert(b.settings.menu_override==IZ_FORCE_OFF);
    press(&b,HidNpadButton_Right);assert(b.settings.menu_override==IZ_FORCE_ON);
    reset(&b,GAME_SETTING_MENU);assert(b.settings.menu_override==IZ_INHERIT);
    reset(&b,GAME_SETTING_ROOM);assert(b.requested_room==IZ_ROOM_DEFAULT_MIB && b.settings.room==iz_room_for_exefs(0,800));
    reset(&b,GAME_SETTING_EXEFS);assert(b.settings.exefs_budget==184 && b.settings.room==IZ_ROOM_DEFAULT_MIB);
    assert(b.settings.learned.enabled && b.settings.learned.good_mask==7 && b.settings.reported_mib==8192);
    reset(&b,GAME_SETTING_REPORTED);assert(!b.settings.reported_mib && !b.settings.learned.enabled &&
        !b.settings.learned.next && !b.settings.learned.good_mask && !b.settings.learned.blocked);
    assert(!b.settings.dlc_enabled && b.settings.native_nvn && b.settings.direct_slot==8);
    b.game_setting=GAME_SETTING_HUD;
    press(&b,HidNpadButton_A);assert(b.settings.hud_override==IZ_FORCE_ON && !b.settings.hud);
    press(&b,HidNpadButton_A);assert(b.settings.hud_override==IZ_FORCE_OFF);
    press(&b,HidNpadButton_R);assert(b.settings.hud==4 && b.settings.hud_override==IZ_FORCE_OFF);
    press(&b,HidNpadButton_R);assert(b.settings.hud==1);
    press(&b,HidNpadButton_L);assert(b.settings.hud==4);
    press(&b,HidNpadButton_Right);assert(b.settings.hud_override==IZ_FORCE_ON);
    press(&b,HidNpadButton_Left);assert(b.settings.hud_override==IZ_FORCE_OFF);
    reset(&b,GAME_SETTING_HUD);assert(b.settings.hud==4 && b.settings.hud_override==IZ_INHERIT && b.settings.direct_slot==8);
    b.settings.hud=0;
    b.game_setting=GAME_SETTING_PERFORMANCE;
    press(&b,HidNpadButton_A);assert(b.dialog==DIALOG_PERFORMANCE);
    press(&b,HidNpadButton_Right);assert(b.settings.performance.value[BR_PROFILE]==BR_FAST);
    press(&b,HidNpadButton_Right);assert(b.settings.performance.value[BR_PROFILE]==BR_CUSTOM);
    press(&b,HidNpadButton_Down);
    press(&b,HidNpadButton_Right);assert(!b.settings.performance.value[BR_PACING]);
    b.settings.native_nvn=false;
    press(&b,HidNpadButton_Right);assert(b.settings.performance.value[BR_PACING]==1);
    b.settings.native_nvn=true;
    press(&b,HidNpadButton_Y);press(&b,HidNpadButton_A);press(&b,HidNpadButton_Left);
    assert(b.settings.performance.value[BR_PACING]==1);
    b.settings.native_nvn=false;
    press(&b,HidNpadButton_Right);assert(!b.settings.performance.value[BR_PACING]);
    b.settings.native_nvn=true;
    press(&b,HidNpadButton_Down);press(&b,HidNpadButton_A);
    assert(b.settings.performance.value[BR_BOOST]);
    press(&b,HidNpadButton_Down);press(&b,HidNpadButton_A);
    // Save from an inactive presentation row, including recovery from a write error.
    Browser trial=b;
    trial.card_ready=trial.card.wanted=true; trial.card_details.active_revision=1;
    trial.last_run=(BrRun){.serial=1,.revision=1,.host=42,.classic=1,.seconds=16,.samples=300,.timing=(15<<16)|49,.profile=BR_CUSTOM};
    trial.last_run.settings=br_profile_stamp(trial.settings.performance);
    trial.host_program_id=42;
    press(&trial,HidNpadButton_ZR); assert(trial.show_run);
    press(&trial,HidNpadButton_R); assert(trial.show_stream);
    press(&trial,HidNpadButton_A); assert(trial.show_stream && !saves);
    press(&trial,HidNpadButton_R); assert(!trial.show_stream);
    press(&trial,HidNpadButton_X); assert(trial.show_run && !saves);
    press(&trial,HidNpadButton_A);
    assert(!trial.show_run && trial.settings.performance.value[BR_PROFILE]==BR_STABLE && !saves);
    Browser changed=b;
    unsigned saved_count=saves;
    fail=true;
    press(&changed,HidNpadButton_X);
    assert(changed.settings_error && changed.dialog==DIALOG_CONFIRM_SETTINGS && saves==saved_count+1);
    press(&changed,HidNpadButton_B);
    assert(changed.dialog==DIALOG_PERFORMANCE && changed.perf_cursor==b.perf_cursor);
    fail=false;
    press(&changed,HidNpadButton_X);
    assert(changed.dialog==DIALOG_OPTIONS && !changed.settings_error && saves==saved_count+2);
    saves=saved_count;
    assert(!b.settings.performance.value[BR_PORTABLE_CAP]);
    press(&b,HidNpadButton_Down);press(&b,HidNpadButton_A);
    assert(!b.settings.performance.value[BR_TV_CAP]);
    press(&b,HidNpadButton_Down);press(&b,HidNpadButton_A);
    assert(!b.settings.performance.value[BR_PORTABLE_PRESET]);
    press(&b,HidNpadButton_Down);press(&b,HidNpadButton_A);
    assert(!b.settings.performance.value[BR_TV_PRESET]);
    press(&b,HidNpadButton_Down);press(&b,HidNpadButton_A);
    assert(!b.settings.performance.value[BR_CHARGE_CAP]);
    press(&b,HidNpadButton_Down);press(&b,HidNpadButton_A);
    assert(!b.settings.performance.value[BR_BOOST] && b.settings.direct_slot==8 && b.settings.native_nvn);
    press(&b,HidNpadButton_B);
    assert(b.dialog==DIALOG_SETTINGS);
    Browser launch_reset=b;
    launch_reset.game_setting=GAME_SETTING_RESET; press(&launch_reset,HidNpadButton_A);
    assert(!launch_reset.settings.dlc_enabled && launch_reset.settings.direct_slot==8 && launch_reset.settings.language==IZ_LANGUAGE_RUSSIAN);
    b.game_setting=GAME_SETTING_NATIVE_NVN;
    press(&b,HidNpadButton_Left); press(&b,HidNpadButton_Left);
    assert(!b.settings.native_nvn);
    press(&b,HidNpadButton_Right); press(&b,HidNpadButton_Right);
    assert(b.settings.native_nvn);
    reset(&b,GAME_SETTING_NATIVE_NVN);assert(!b.settings.native_nvn);
    press(&b,HidNpadButton_B);assert(b.dialog==DIALOG_CONFIRM_SETTINGS && !saves);
    press(&b,HidNpadButton_B);assert(b.dialog==DIALOG_SETTINGS && settings_dirty(&b));
    press(&b,HidNpadButton_B);press(&b,HidNpadButton_Down);press(&b,HidNpadButton_A);
    assert(b.dialog==DIALOG_OPTIONS && !saves && !settings_dirty(&b));
    b.dialog=DIALOG_SETTINGS;press(&b,HidNpadButton_B);assert(b.dialog==DIALOG_OPTIONS && !saves);
    b.dialog=DIALOG_SETTINGS;b.settings=b.original_settings;b.requested_room=b.settings.room;
    reset(&b,GAME_SETTING_REPORTED);press(&b,HidNpadButton_X);
    assert(b.dialog==DIALOG_OPTIONS && saves==1 && b.settings.exefs_budget==800);
    b.dialog=DIALOG_SETTINGS;fail=true;press(&b,HidNpadButton_B);assert(saves==1);press(&b,HidNpadButton_A);
    assert(b.dialog==DIALOG_CONFIRM_SETTINGS && b.settings_error && saves==2);
    fail=false;press(&b,HidNpadButton_A);assert(b.dialog==DIALOG_OPTIONS && saves==3);
    b.dialog=DIALOG_SETTINGS;b.settings.room=1;press(&b,HidNpadButton_B);
    assert(b.dialog==DIALOG_CONFIRM_SETTINGS && saves==3);
    press(&b,HidNpadButton_Down);press(&b,HidNpadButton_A);assert(b.dialog==DIALOG_OPTIONS && saves==3);
    b.dialog=DIALOG_SETTINGS;b.options_game=(Entry){.switch1=true};b.game_settings_title=UINT64_C(0x0100cd801ce5e000);
    b.settings.exefs_budget=0;reset(&b,GAME_SETTING_ROOM);assert(b.settings.room==544);
    b.settings.learned.enabled=true;reset(&b,GAME_SETTING_REPORTED);assert(b.settings.learned.enabled);
    reset(&b,GAME_SETTING_RESET);assert(b.settings.learned.enabled && b.settings.direct_slot==8);
    b.game_setting=GAME_SETTING_PERFORMANCE;press(&b,HidNpadButton_A);
    press(&b,HidNpadButton_Left);assert(b.settings.performance.value[BR_PROFILE]==BR_CUSTOM);
    press(&b,HidNpadButton_Down);
    b.settings.performance.value[BR_FORCE_FPS]=2;
    press(&b,HidNpadButton_A);
    assert(!b.settings.performance.value[BR_FORCE_FPS] && !b.settings.performance.value[BR_PACING]);
    for(unsigned i=0;i<br_tuning_rows(true);i++){
        assert(b.perf_cursor==i+1);
        press(&b,HidNpadButton_Left);
        unsigned field=br_tuning_row(i,true);
        if(field==BR_POWER) {
            assert(!b.settings.performance.value[field]);
            press(&b,HidNpadButton_Right);assert(b.settings.performance.value[field]==1);
            press(&b,HidNpadButton_Right);assert(b.settings.performance.value[field]==1);
            press(&b,HidNpadButton_Left);assert(!b.settings.performance.value[field]);
            press(&b,HidNpadButton_Left);assert(!b.settings.performance.value[field]);
            press(&b,HidNpadButton_A);assert(b.settings.performance.value[field]==1);
            press(&b,HidNpadButton_Y);assert(!b.settings.performance.value[field]);
            press(&b,HidNpadButton_A);
        }
        assert(b.settings.performance.value[field]==br_choices(field,true)-1);
        for(unsigned j=0;j<i;++j) assert(br_tuning_row(j,true)!=field);
        press(&b,HidNpadButton_Down);
    }
    assert(br_needs_overlay(b.settings.performance));
    assert(!strcmp(br_engine_preference(b.settings.performance,"framerate"),"120"));
    assert(!strcmp(br_engine_preference(b.settings.performance,"fsr"),"adaptive"));
    press(&b,HidNpadButton_A);
    assert(!b.perf_cursor && !br_needs_overlay(b.settings.performance) && b.settings.direct_slot==8 && b.settings.learned.enabled);
}
'''
with tempfile.TemporaryDirectory() as work:
    c, exe = Path(work)/'check.c', Path(work)/'check'
    c.write_text(code)
    subprocess.run(['cc','-std=gnu17','-Wall','-Wextra','-Werror','-ffunction-sections',
                    '-fdata-sections','-Isrc',str(c),'src/settings.c','-Wl,--gc-sections','-o',str(exe)],
                   cwd=repo,check=True)
    subprocess.run([exe],check=True)
print('Game settings reset: individual rows, title defaults, memory bounds, learned values, slot preservation, save and discard passed.')
