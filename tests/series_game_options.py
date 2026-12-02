"""Run the actual option filters, scrolling list and native submenu dispatcher."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1]
browser = (root/'src/browser.c').read_text()
layered = (root/'src/layered/input.inc').read_text()

def section(s, start, end):
    return s.split(start,1)[1].split(end,1)[0]

enums = 'enum { GAME_OPTION_SAVES,' + section(browser, 'enum { GAME_OPTION_SAVES,', 'enum { GAME_SETTING_LANGUAGE')
filter_fn = 'static bool game_option_available' + section(browser, 'static bool game_option_available', '#ifndef IZ_PREVIEW')
draw = 'static void draw_game_options' + section(browser, 'static void draw_game_options', 'static bool game_setting_visible')
hook = 'static void open_selected_layered_section(Browser *b, const char *self) {' + section(
    layered, 'static void open_selected_layered_section(Browser *b, const char *self) {', 'static void open_home_catalog')
code = '''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
typedef struct { bool incomplete, nup, loose, switch1, archive, layered_only; unsigned long long title_id; } Entry;
typedef struct { int screen,cursor; bool settings_only; } IzLayeredSession;
typedef struct { unsigned game_option; IzLayeredSession layered; } Browser;
enum { TEXT, PANEL, TITLE_TEXT, MUTED, BODY_TEXT, FOOTER_TEXT, IZ_LFS_SETTINGS, IZ_LAYERED_MODS_ROW, IZ_LAYERED_DONOR_ROW, HidNpadButton_A };
#define text(...) ((void)0)
static const char *ui_label(const char *s) { return s; }
static const char *rows[16]; static int count, selected, act;
static void game_menu_row(int y,const char *label,const char *detail,bool active,bool danger) {
    (void)detail; (void)danger; assert(y>=419 && y<=419+7*63);
    if(active) selected=count;
    rows[count++]=label;
}
static void layered_settings_input(Browser *b,const char *self,int key) {
    assert(!strcmp(self,"app") && key==HidNpadButton_A);
    act=b->layered.cursor;
}
''' + enums + filter_fn + draw + hook + '''
int main(void) {
    Entry game={.switch1=true,.title_id=1,.archive=true};
    Browser b={.game_option=GAME_OPTION_SAVES,.layered={.screen=IZ_LFS_SETTINGS,.settings_only=true}};
    draw_game_options(&b,&game); assert(count==8 && selected==0);
    const char *order[]={"Saved data","RomFS mod sets","Donor","Updates & add-ons","Diagnostics"};
    for (int i=0;i<5;i++) assert(!strcmp(rows[i],order[i]));
    b.game_option=GAME_OPTION_DELETE_ALL_SAVES; count=0; draw_game_options(&b,&game);
    assert(count==8 && selected==7 && !strcmp(rows[7],"Delete saved data"));
    game=(Entry){.nup=true,.title_id=2};
    assert(!game_option_available(&game,GAME_OPTION_DONOR) && !game_option_available(&game,GAME_OPTION_MODS));
    assert(game_option_available(&game,GAME_OPTION_UPDATES));
    game=(Entry){.archive=true,.title_id=2,.incomplete=true};
    assert(!game_option_available(&game,GAME_OPTION_UPDATES) && !game_option_available(&game,GAME_OPTION_MODS));
    b.game_option=GAME_OPTION_MODS; open_selected_layered_section(&b,"app"); assert(act==IZ_LAYERED_MODS_ROW);
    b.game_option=GAME_OPTION_DONOR; open_selected_layered_section(&b,"app"); assert(act==IZ_LAYERED_DONOR_ROW);
    b.layered.settings_only=false; b.game_option=GAME_OPTION_MODS; open_selected_layered_section(&b,"app"); assert(act==IZ_LAYERED_DONOR_ROW);
}
'''
with tempfile.TemporaryDirectory() as work:
    src,exe=Path(work)/'test.c', Path(work)/'test'
    src.write_text(code)
    subprocess.run(['cc','-std=c17','-Wall','-Werror',str(src),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
print('Game menu priority, context-sensitive actions, direct shortcuts and scrolling through destructive actions passed.')
