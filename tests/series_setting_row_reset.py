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
typedef struct { bool switch1,layered_only,nup,loose; } Entry;
typedef struct {
    Entry options_game; IzGameSettings settings,original_settings;
    uint64_t game_settings_title;
    unsigned game_setting,requested_room,dialog,settings_return;
    bool settings_discard,settings_error,settings_exit,exit_requested;
} Browser;
enum { HidNpadButton_A=1,HidNpadButton_B=2,HidNpadButton_X=4,HidNpadButton_Up=8,HidNpadButton_Down=16,
       HidNpadButton_StickLUp=32,HidNpadButton_StickLDown=64,HidNpadButton_Y=128 };
enum { DIALOG_SETTINGS,DIALOG_OPTIONS,DIALOG_ROOM,DIALOG_EXEFS,DIALOG_REPORTED_MEMORY,DIALOG_LANGUAGE,
       DIALOG_CONFIRM_SETTINGS,LAYERED_SAVE_SWITCH_SETTINGS };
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
for signature in ('static bool game_setting_visible(', 'static bool settings_dirty(',
                  'static unsigned min_room_for_settings(', 'static void confirm_game_settings(',
                  'static void reset_game_setting(', 'static void finish_game_settings(', 'static void update_game_settings('):
    code += function(signature)
code += r'''
static void press(Browser *b, unsigned keys) {update_game_settings(b,"app",keys);}
static void reset(Browser *b,unsigned row) {b->game_setting=row;press(b,HidNpadButton_X);}
int main(void) {
    Browser b={.game_settings_title=IZ_SPORTS_RESORT_TITLE_ID,.options_game={.nup=true}};
    b.settings=(IzGameSettings){.learned={true,8192,7,6400},.room=1024,.exefs_budget=800,
        .reported_mib=8192,.direct_slot=8,.language=IZ_LANGUAGE_RUSSIAN,.native_nvn=true,.dlc_enabled=false};
    b.original_settings=b.settings;b.requested_room=1024;
    reset(&b,GAME_SETTING_LANGUAGE);assert(b.settings.language==IZ_LANGUAGE_DEFAULT && b.settings.reported_mib==8192);
    reset(&b,GAME_SETTING_ROOM);assert(b.requested_room==IZ_ROOM_DEFAULT_MIB && b.settings.room==iz_room_for_exefs(0,800));
    reset(&b,GAME_SETTING_EXEFS);assert(b.settings.exefs_budget==184 && b.settings.room==IZ_ROOM_DEFAULT_MIB);
    assert(b.settings.learned.enabled && b.settings.learned.good_mask==7 && b.settings.reported_mib==8192);
    reset(&b,GAME_SETTING_REPORTED);assert(!b.settings.reported_mib && !b.settings.learned.enabled &&
        !b.settings.learned.next && !b.settings.learned.good_mask && !b.settings.learned.blocked);
    assert(!b.settings.dlc_enabled && b.settings.native_nvn && b.settings.direct_slot==8);
    Browser launch_reset=b;
    launch_reset.game_setting=GAME_SETTING_RESET; press(&launch_reset,HidNpadButton_A);
    assert(!launch_reset.settings.dlc_enabled && launch_reset.settings.direct_slot==8);
    reset(&b,GAME_SETTING_NATIVE_NVN);assert(!b.settings.native_nvn);
    press(&b,HidNpadButton_Y);assert(b.dialog==DIALOG_OPTIONS && !saves && !settings_dirty(&b));
    b.dialog=DIALOG_SETTINGS;press(&b,HidNpadButton_B);assert(b.dialog==DIALOG_OPTIONS && !saves);
    b.dialog=DIALOG_SETTINGS;b.settings=b.original_settings;b.requested_room=b.settings.room;
    reset(&b,GAME_SETTING_REPORTED);press(&b,HidNpadButton_B);
    assert(b.dialog==DIALOG_OPTIONS && saves==1 && b.settings.exefs_budget==800);
    b.dialog=DIALOG_SETTINGS;fail=true;press(&b,HidNpadButton_B);
    assert(b.dialog==DIALOG_CONFIRM_SETTINGS && b.settings_error && saves==2);
    fail=false;press(&b,HidNpadButton_A);assert(b.dialog==DIALOG_OPTIONS && saves==3);
    b.dialog=DIALOG_SETTINGS;b.settings.room=1;press(&b,HidNpadButton_B);
    assert(b.dialog==DIALOG_CONFIRM_SETTINGS && saves==3);
    press(&b,HidNpadButton_Down);press(&b,HidNpadButton_A);assert(b.dialog==DIALOG_OPTIONS && saves==3);
    b.dialog=DIALOG_SETTINGS;b.options_game=(Entry){.switch1=true};b.game_settings_title=UINT64_C(0x0100cd801ce5e000);
    b.settings.exefs_budget=0;reset(&b,GAME_SETTING_ROOM);assert(b.settings.room==544);
    b.settings.learned.enabled=true;reset(&b,GAME_SETTING_REPORTED);assert(b.settings.learned.enabled);
    reset(&b,GAME_SETTING_RESET);assert(b.settings.learned.enabled && b.settings.direct_slot==8);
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
