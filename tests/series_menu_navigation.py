"""Drive real file, global settings, donor and mod list handlers through the Switch input path."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
browser = (repo / 'src/browser.c').read_text()
layered = (repo / 'src/layered/input.inc').read_text()
session = (repo / 'src/layered/session.h').read_text()

def portion(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))]

code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
typedef uint64_t u64;
typedef struct { int x,y; } HidAnalogStickState;
enum { HidNpadButton_Left=1, HidNpadButton_Right=2, HidNpadButton_Up=4, HidNpadButton_Down=8,
       HidNpadButton_StickLLeft=16, HidNpadButton_StickLRight=32, HidNpadButton_StickLUp=64, HidNpadButton_StickLDown=128,
       HidNpadButton_AnyLeft=1|16|256, HidNpadButton_AnyRight=2|32|512, HidNpadButton_AnyUp=4|64|1024, HidNpadButton_AnyDown=8|128|2048,
       HidNpadButton_A=1<<12, HidNpadButton_B=1<<13, HidNpadButton_L=1<<14, HidNpadButton_R=1<<15,
       HidNpadButton_X=1<<16, HidNpadButton_Y=1<<17, HidNpadButton_Minus=1<<18 };
#include "grid_navigation.h"
#include "content_grid.h"
#include "menu_keys.h"
'''
code += portion(browser, 'typedef enum { VIEW_LIBRARY', 'enum { DIAG_IMAGE')
code += portion(session, 'typedef enum {\n    IZ_LFS_SETTINGS', '} IzLayeredScreen;') + '} IzLayeredScreen;\n'
code += r'''
enum { GAME_COLUMNS=4,GAME_ROWS=2,GAME_PAGE=8,FILE_PAGE=10,HISTORY_NO_ACTION=0,IZ_DONOR_TITLE=2,IZ_LANGUAGE_DEFAULT=16 };
typedef unsigned IzGameLanguage;
typedef struct { unsigned language,save_slot,menu_keys; bool auto_clean,progress_screens,overlay_sidebar,remember_overlay,in_game_menu,show_hud,layered1,layered2,route_error; } Settings;
typedef struct { bool switch1; } Entry;
typedef struct {
    IzLayeredScreen screen; int cursor,donor_count; struct {unsigned pending;} edits;
    char data[20],donor_issue[20]; u64 donors[12];
    struct { u64 program; char message[200]; } atmosphere;
    struct { int mode; u64 donor; bool pinned_donor; } settings;
} IzLayeredSession;
typedef struct {
    Dialog dialog; View view, save_return_view; IzLayeredSession layered;
    bool history_policy,history_menu,history_details,switch_saves_active,show_all,settings_discard,settings_error;
    bool game_options_tools, draft_paths, session_paths;
    unsigned history_job,history_target,global_setting,global_top;
    size_t count,selected,first,library_column;
    struct { char path[512]; } launch_focus;
    Entry items[32]; Settings global_settings,original_global_settings;
} Browser;
typedef struct { int unused; } Scan;
static unsigned actions, launches, toggles, saves;
static bool library_game(const Browser *b) {return b->view==VIEW_LIBRARY && b->count;}
static void select_entry(Browser *b,size_t i) {b->selected=i;}
static size_t game_rows(size_t n) {return (n+GAME_COLUMNS-1)/GAME_COLUMNS;}
static size_t page_size(const Browser *b) {return b->view==VIEW_LIBRARY?GAME_PAGE:FILE_PAGE;}
#define back(...) (++actions)
#define switch_view(...) (++actions)
#define open_game_options(...) (++actions)
#define open_diagnostics(...) (++actions)
#define scan_begin(...) (++actions)
#define notice(...) ((void)0)
static bool open_entry(Browser *b, Scan *scan,const char *self) {(void)b;(void)scan;(void)self;++actions;return true;}
#define global_disk_settings_dirty(...) true
#define global_settings_dirty(...) true
#define save_paths_setting(...) ((void)0)
#define toggle_paths_setting(...) (++toggles)
#define iz_save_library_settings(...) (++saves)
#define iz_layered_donor_modes(...) 0
#define layered_settings_changed(...) (++actions)
#define iz_layered_settings_write(...) (++saves)
#define layered_request_start(...) (++launches)
#define iz_layered_switch2_session(l) (false)
#define iz_layered_full_donors(l) (false)
#define iz_layered_donor_block(l, cursor) NULL
#define layered_note(...) ((void)0)
#define layered_back(...) (++actions)
#define start_layered_work(...) (++actions)
#define save_mod_edits(...) true
#define open_mod_inbox(...) (++actions)
#define open_mod_upload(...) (++actions)
#define iz_modsets_count() 12
#define iz_modsets_save() (++saves)
#define iz_modset_toggle(...) (++toggles)
#define iz_modset_move(cursor,delta) ((cursor)+(delta))
static const u64 grid_up=HidNpadButton_Up|HidNpadButton_StickLUp,grid_down=HidNpadButton_Down|HidNpadButton_StickLDown;
'''
code += portion(browser,'typedef struct { Dialog dialog; unsigned page;', 'static bool update_grid_scroll')
code += portion(browser,'static void move(Browser','static u64 menu_buttons')
code += portion(browser,'static bool browse(Browser','\n#include "library_performance.h"')
code += portion(browser,'static void edit_language','// A fingerprint')
code += portion(browser,'static bool review_global_settings','static unsigned min_room')
code += portion(browser,'static void update_global_settings','static void edit_memory')
code += '''
static void donor_or_mods(Browser *b, u64 keys) {
    IzLayeredSession *l=&b->layered; const bool launch=true,accept=keys&HidNpadButton_A;
    switch(l->screen) {
''' + portion(layered,'        case IZ_LFS_CHOOSE_DONOR: {','        case IZ_LFS_CHOOSE_ARCHIVE:') + portion(
    layered,'        case IZ_LFS_MODSETS:\n','        case IZ_LFS_DUPLICATES:') + '''
        default: assert(false);
    }
}
'''
code += r'''
typedef struct { NavigationRepeat repeat; NavigationPage previous; u64 now; } Pad;
static const HidAnalogStickState neutral={0},down={0,-22000},right={22000,0};
static u64 frame(Browser *b,Pad *p,u64 held,u64 pressed,HidAnalogStickState l,HidAnalogStickState r) {
    u64 key=page_buttons(&p->repeat,&p->previous,navigation_page(b),true,held,pressed,l,r,p->now);
    p->now+=GRID_REPEAT_INTERVAL_NS;
    return key;
}
static void release(Browser *b,Pad *p) {assert(!frame(b,p,0,0,neutral,neutral));}
static void files_and_dialog(void) {
    Browser b={.view=VIEW_FILES,.count=32}; Pad p={0};
    for (unsigned i=0;i<10;i++) browse(&b,NULL,"app",frame(&b,&p,0,0,neutral,down));
    assert(b.selected==8 && !actions);
    // An asynchronous page change cannot turn the held stick into another first press.
    b.dialog=DIALOG_GLOBAL_SETTINGS;
    for (unsigned i=0;i<10;i++) update_global_settings(&b,frame(&b,&p,0,0,neutral,down));
    assert(b.global_setting==GLOBAL_LANGUAGE);
    release(&b,&p);
    for (unsigned i=0;i<5;i++) update_global_settings(&b,frame(&b,&p,0,0,down,neutral));
    assert(b.global_setting==GLOBAL_LAUNCH1);
    update_global_settings(&b,HidNpadButton_Right);
    assert(b.global_settings.layered1 && !b.global_settings.layered2);
    update_global_settings(&b,HidNpadButton_Down);
    assert(b.global_setting==GLOBAL_LAUNCH2);
    update_global_settings(&b,HidNpadButton_A);
    assert(b.global_settings.layered2);
    update_global_settings(&b,HidNpadButton_Left);
    assert(b.global_settings.layered1 && !b.global_settings.layered2);
    update_global_settings(&b,HidNpadButton_Down);
    assert(b.global_setting==GLOBAL_GAME_MENU);
    update_global_settings(&b,HidNpadButton_A);
    assert(b.global_settings.in_game_menu && !b.global_settings.show_hud);
    update_global_settings(&b,HidNpadButton_Down);
    assert(b.global_setting==GLOBAL_SHORTCUT);
    update_global_settings(&b,HidNpadButton_Left);
    assert(b.global_settings.menu_keys==BR_KEYS_COUNT-1);
    update_global_settings(&b,HidNpadButton_Right);
    update_global_settings(&b,HidNpadButton_A);
    assert(b.global_settings.menu_keys==BR_KEYS_HOLD);
    update_global_settings(&b,HidNpadButton_Down);
    assert(b.global_setting==GLOBAL_HUD);
    update_global_settings(&b,HidNpadButton_Right);
    update_global_settings(&b,HidNpadButton_Right);
    assert(b.global_settings.in_game_menu && b.global_settings.show_hud);
    update_global_settings(&b,HidNpadButton_Left);
    assert(b.global_settings.in_game_menu && !b.global_settings.show_hud);
    update_global_settings(&b,HidNpadButton_Down);
    assert(b.global_setting==GLOBAL_OVERLAY);
    update_global_settings(&b,HidNpadButton_A);
    assert(b.global_settings.overlay_sidebar);
    update_global_settings(&b,HidNpadButton_Down);
    assert(b.global_setting==GLOBAL_REMEMBER);
    update_global_settings(&b,HidNpadButton_A);
    assert(b.global_settings.remember_overlay);
    update_global_settings(&b,HidNpadButton_Down);
    assert(b.global_setting==GLOBAL_PROGRESS);
    release(&b,&p);
    for (unsigned i=0;i<15;i++) update_global_settings(&b,frame(&b,&p,0,0,neutral,right));
    assert(b.global_settings.progress_screens); // toggle once
    release(&b,&p);
    while (b.global_setting<GLOBAL_PATHS) update_global_settings(&b,HidNpadButton_Down);
    assert(b.global_top==GLOBAL_SETTING_COUNT-GLOBAL_VISIBLE && !toggles);
    update_global_settings(&b,HidNpadButton_Up);
    assert(b.global_top==GLOBAL_SETTING_COUNT-GLOBAL_VISIBLE);
    update_global_settings(&b,HidNpadButton_Down);
    for (unsigned i=0;i<14;i++) update_global_settings(&b,frame(&b,&p,HidNpadButton_Right,i?0:HidNpadButton_Right,neutral,neutral));
    assert(toggles==1);
    release(&b,&p);
    b.dialog=DIALOG_GLOBAL_LANGUAGE;
    for (unsigned i=0;i<6;i++) update_global_settings(&b,frame(&b,&p,0,0,neutral,down));
    assert(b.global_settings.language==8);
    b.dialog=DIALOG_CONFIRM_GLOBAL;
    for (unsigned i=0;i<6;i++) update_global_settings(&b,frame(&b,&p,0,0,neutral,down));
    assert(!b.settings_discard && !saves);
    release(&b,&p);
    update_global_settings(&b,frame(&b,&p,HidNpadButton_A,HidNpadButton_A,neutral,neutral));
    assert(saves==1 && b.dialog==DIALOG_NONE);
    b.dialog=DIALOG_GLOBAL_SETTINGS;b.global_settings.language=9;
    update_global_settings(&b,HidNpadButton_B);
    assert(b.dialog==DIALOG_CONFIRM_GLOBAL && saves==1);
    update_global_settings(&b,HidNpadButton_Down);
    update_global_settings(&b,HidNpadButton_A);
    assert(saves==1 && b.dialog==DIALOG_NONE && b.global_settings.language==8);
    b.dialog=DIALOG_GLOBAL_SETTINGS;b.global_settings.language=9;
    update_global_settings(&b,HidNpadButton_B);
    assert(saves==1 && b.dialog==DIALOG_CONFIRM_GLOBAL);
    update_global_settings(&b,HidNpadButton_A);
    assert(saves==2 && b.dialog==DIALOG_NONE && b.original_global_settings.language==9);
    b.dialog=DIALOG_GLOBAL_SETTINGS;b.draft_paths=true;
    update_global_settings(&b,HidNpadButton_B);
    assert(saves==2 && b.dialog==DIALOG_CONFIRM_GLOBAL);
    b.dialog=DIALOG_GLOBAL_SETTINGS;b.draft_paths=false;b.global_settings.auto_clean=true;
    update_global_settings(&b,HidNpadButton_X);
    assert(saves==3 && b.dialog==DIALOG_NONE && b.original_global_settings.auto_clean);
    b.dialog=DIALOG_NONE;
    for (unsigned i=0;i<8;i++) browse(&b,NULL,"app",frame(&b,&p,HidNpadButton_A,0,neutral,neutral));
    assert(!actions); // the held confirmation cannot open a file
    release(&b,&p);
    b.view=VIEW_SAVES;
    for(unsigned i=0;i<6;i++) browse(&b,NULL,"app",frame(&b,&p,0,0,neutral,down));
    assert(b.selected==12);
}
static void donor_and_mods(void) {
    Browser scope={.dialog=DIALOG_LAYERED};
    const IzLayeredScreen lists[]={IZ_LFS_SETTINGS,IZ_LFS_DUPLICATES,IZ_LFS_CHOOSE_ARCHIVE,IZ_LFS_CHOOSE_DONOR};
    for(unsigned i=0;i<sizeof lists/sizeof *lists;++i){scope.layered.screen=lists[i];assert(navigation_page(&scope).axes==(HidNpadButton_Up|HidNpadButton_Down));}
    scope.layered.screen=IZ_LFS_MODS_MENU;
    assert(navigation_page(&scope).axes==(HidNpadButton_Up|HidNpadButton_Down));
    scope.layered.screen=IZ_LFS_MODSETS;
    assert(navigation_page(&scope).axes==(HidNpadButton_Up|HidNpadButton_Down|HidNpadButton_Left|HidNpadButton_Right));
    Browser b={.dialog=DIALOG_LAYERED,.layered={.screen=IZ_LFS_CHOOSE_DONOR,.donor_count=9}};
    Pad p={0}; unsigned old_toggles=toggles;
    for(unsigned i=0;i<18;i++) donor_or_mods(&b,frame(&b,&p,0,0,down,neutral));
    assert(b.layered.cursor==8 && !launches && !actions);
    const u64 held=HidNpadButton_A|HidNpadButton_Down;
    donor_or_mods(&b,frame(&b,&p,held,HidNpadButton_A,down,neutral));
    assert(launches==1);
    b.layered.screen=IZ_LFS_MODSETS; b.layered.cursor=0;
    for(unsigned i=0;i<9;i++) donor_or_mods(&b,frame(&b,&p,held,0,down,neutral));
    for(unsigned i=0;i<9;i++) donor_or_mods(&b,frame(&b,&p,0,0,down,neutral));
    assert(!b.layered.cursor && toggles==old_toggles && launches==1);
    release(&b,&p);
    donor_or_mods(&b,frame(&b,&p,HidNpadButton_Right,HidNpadButton_Right,neutral,neutral));
    assert(b.layered.cursor==8);
    release(&b,&p);
    for(unsigned i=0;i<6;i++) donor_or_mods(&b,frame(&b,&p,0,0,neutral,down));
    assert(b.layered.cursor==12 && toggles==old_toggles); // Atmosphere row
    release(&b,&p);
    donor_or_mods(&b,frame(&b,&p,HidNpadButton_R,HidNpadButton_R,neutral,neutral));
    assert(b.layered.cursor==12); // source row cannot reorder local packs
    release(&b,&p);
    donor_or_mods(&b,frame(&b,&p,HidNpadButton_Up,HidNpadButton_Up,neutral,neutral));
    assert(b.layered.cursor==11);
    release(&b,&p);
    for(unsigned i=0;i<9;i++) donor_or_mods(&b,frame(&b,&p,HidNpadButton_A,i?0:HidNpadButton_A,neutral,neutral));
    assert(toggles==old_toggles+1);
    release(&b,&p);
    for(unsigned i=0;i<9;i++) donor_or_mods(&b,frame(&b,&p,HidNpadButton_L,i?0:HidNpadButton_L,neutral,neutral));
    assert(b.layered.cursor==10); // held L cannot keep moving a mod's priority
}
static void startup_and_empty_list(void) {
    Browser b={.view=VIEW_LIBRARY}; Pad p={0};
    assert(!page_buttons(&p.repeat,&p.previous,navigation_page(&b),false,0,0,down,neutral,0));
    assert(!frame(&b,&p,0,0,down,neutral));
    release(&b,&p);
    assert(frame(&b,&p,0,0,down,neutral)==HidNpadButton_Down);
    b.count=32;
    for(unsigned i=0;i<8;i++) assert(!frame(&b,&p,0,0,down,neutral));
    release(&b,&p);
    assert(frame(&b,&p,0,0,down,neutral)==HidNpadButton_Down);
}
static void guarded_pages(void) {
    Browser b={.dialog=DIALOG_SAVE_HISTORY}; Pad p={0};
    for(unsigned i=0;i<5;i++) assert(!!frame(&b,&p,0,0,down,neutral)==(i==0 || i>=3));
    b.history_menu=true; assert(!frame(&b,&p,0,0,down,neutral)); release(&b,&p);
    for(unsigned i=0;i<5;i++) assert(!!frame(&b,&p,0,0,neutral,down)==(i==0 || i>=3));
    b.history_target=3; assert(!frame(&b,&p,0,0,neutral,down)); release(&b,&p);
    for(unsigned i=0;i<12;i++) assert(!!frame(&b,&p,0,0,neutral,down)==(i==0));
    Dialog confirm[]={DIALOG_DELETE,DIALOG_DELETE_ALL_SAVES,DIALOG_CONFIRM_COMPATIBILITY,DIALOG_CANCEL_TRANSFER,
                      DIALOG_STORAGE,DIALOG_CONFIRM_SETTINGS,DIALOG_HOST_REQUIRED};
    for(unsigned j=0;j<sizeof(confirm)/sizeof(*confirm);j++){
        b.dialog=confirm[j]; assert(!frame(&b,&p,0,0,neutral,down)); release(&b,&p);
        for(unsigned i=0;i<8;i++) assert(!!frame(&b,&p,0,0,neutral,down)==(i==0));
    }
}
static void archives_navigation(void) {
    Browser b={.dialog=DIALOG_ARCHIVES}; Pad p={0};
    for(unsigned i=0;i<5;i++) assert(!!frame(&b,&p,0,0,neutral,down)==(i==0 || i>=3));
    release(&b,&p);
    assert(frame(&b,&p,HidNpadButton_Down,HidNpadButton_Down,neutral,neutral)==HidNpadButton_Down);
}
int main(void) {files_and_dialog();donor_and_mods();guarded_pages();archives_navigation();startup_and_empty_list();}
'''
with tempfile.TemporaryDirectory() as work:
    src,exe=Path(work)/'test.c',Path(work)/'test'
    src.write_text(code)
    subprocess.run(['cc','-std=c17','-Wall','-Wextra','-Werror','-Isrc',str(src),'-o',str(exe)],cwd=repo,check=True)
    subprocess.run([exe],check=True)
print('Menu input passed real file/save browsing, global settings, language, donor and mod handlers, held confirmations and submenu changes.')
