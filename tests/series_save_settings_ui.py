"""Exercise the real Saved data submenu without changing the existing save routes."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
source = (repo / 'src/layered/input.inc').read_text()
session = (repo / 'src/layered/session.c').read_text()
draw = (repo / 'src/layered/draw.inc').read_text()


def section(data, start, end):
    begin = data.index(start)
    return data[begin:data.index(end, begin)]


code = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "layered/session.h"
typedef uint64_t u64;
enum { grid_up=1, grid_down=2, HidNpadButton_Left=4, HidNpadButton_Right=8,
       HidNpadButton_StickLLeft=16, HidNpadButton_StickLRight=32,
       HidNpadButton_A=64, HidNpadButton_L=128, HidNpadButton_X=256,
       HidNpadButton_B=512, HidNpadButton_R=1024, HidNpadButton_Y=2048,
       GAME_OPTION_SAVES=1,DIALOG_OPTIONS=2,LAYERED_PATCH_CATALOG, LAYERED_MOD_SETS };
typedef struct { IzLayeredSession layered; int game_option,layered_parent;
    struct { char name[2]; } layered_entry;
    struct { bool active; } layered_options;
} Browser;
static int visits,exits;
static void open_saves(Browser *b){(void)b; ++visits;}
static void close_layered_options_editor(Browser *b){(void)b; ++exits;}
static void open_layered_game_options(Browser *b){(void)b; ++exits;}
static unsigned writes, jobs, changed;
static bool save_ok = true;
static IzLayeredSettings persisted;
static bool save_layered_options(Browser *b) {
    ++writes; if (save_ok) persisted=b->layered.settings; return save_ok;
}
IzLayeredConfigStatus iz_layered_settings_load(const char *p, IzLayeredSettings *s) { (void)p;(void)s;assert(0);return IZ_CONFIG_ERROR; }
static void layered_settings_changed(IzLayeredSession *l) { ++changed;l->preview_ready=false;l->preview=(LfsPreview){0}; }
static void layered_pick_donor(Browser *b, const char *s) { (void)b;(void)s;assert(0); }
static void start_layered_work(Browser *b,const char *s,int a) { (void)b;(void)s;(void)a;++jobs; }
static bool host_blocks_game(Browser *b,void *e) { (void)b;(void)e;assert(0);return false; }
static void show_switch2_host_required(Browser *b,const char *n) { (void)b;(void)n;assert(0); }
static void layered_request_start(Browser *b,const char *s) { (void)b;(void)s;assert(0); }
static void layered_back(Browser *b) { iz_layered_back(&b->layered); }
'''
code += section(session, 'void iz_layered_show(', 'void iz_layered_choose_archive(')
code += section(source, 'static void layered_note(', 'static bool save_mod_edits(')
code += section(source, 'static void layered_settings_input(', 'static void open_selected_layered_section(')
code += section(draw, 'static bool layered_own_save_selected(', 'static void draw_layered_saved_data(')
code += r'''
bool iz_layered_settings_write(const char *p,const IzLayeredSettings *s){
    assert(*p);++writes; if(save_ok)persisted=*s; return save_ok;
}
#include "layered/edit_input.inc"
static void press(Browser *b,u64 key) {
    if(!layered_editor_input(b,key)) layered_settings_input(b,"test-app",key);
}
static void summary(IzLayeredSession *l,const char *expected) {
    char text[128];layered_save_summary(l,text,sizeof text);assert(!strcmp(text,expected));
}
static void check(bool switch1) {
    Browser b={0};IzLayeredSession *l=&b.layered;
    l->nsz=switch1;l->settings_only=true;l->id=UINT64_C(0x0100000000010000);
    l->metadata.kind=1;l->cursor=IZ_LAYERED_DONOR_ROW;
    l->settings=(IzLayeredSettings){.slot=1,.self_slot=7,.sdsaves=true,.standin=IZ_STANDIN_ON};
    l->metadata.kind=4; l->cursor=IZ_LAYERED_STANDIN_ROW;
    press(&b,HidNpadButton_A);assert(l->settings.overlay32 && !iz_layered_card_saves(l));
    press(&b,HidNpadButton_A);assert(!l->settings.overlay32 && l->settings.standin==IZ_STANDIN_ON);
    l->screen=IZ_LFS_SAVED_DATA;
    assert(!iz_layered_row_visible(l,IZ_LAYERED_SD_ROW) && !iz_layered_row_visible(l,IZ_LAYERED_IMPORT_ROW));
    assert(iz_layered_row_visible(l,IZ_LAYERED_SLOT_ROW));
    l->screen=IZ_LFS_SETTINGS;l->cursor=IZ_LAYERED_DONOR_ROW;l->metadata.kind=1;
    IzLayeredSettings before=l->settings;
    press(&b,grid_down);assert(l->cursor==IZ_LAYERED_SAVED_DATA_ROW);
    press(&b,HidNpadButton_Right);assert(l->screen==IZ_LFS_SETTINGS);
    press(&b,HidNpadButton_A);
    assert(l->screen==IZ_LFS_SAVED_DATA && l->cursor==IZ_LAYERED_SLOT_ROW);
    assert(!memcmp(&before,&l->settings,sizeof before));
    summary(l,"SD card · Slot 1");
    press(&b,grid_up);assert(l->cursor==IZ_LAYERED_SLOT_ROW);
    press(&b,HidNpadButton_L);assert(l->screen==IZ_LFS_SAVED_DATA);
    press(&b,HidNpadButton_Left);assert(l->settings.slot==9);
    press(&b,HidNpadButton_A);assert(l->settings.slot==1);
    l->profile_slot=4;
    press(&b,HidNpadButton_A);assert(l->screen==IZ_LFS_MESSAGE && l->settings.slot==1);
    assert(iz_layered_back(l) && l->screen==IZ_LFS_SAVED_DATA);
    summary(l,"SD card · Slot 4 · mod profile");l->profile_slot=0;
    press(&b,grid_down);assert(l->cursor==IZ_LAYERED_SD_ROW);
    press(&b,HidNpadButton_A);assert(!l->settings.sdsaves && l->settings.slot==1 && l->settings.self_slot==7);
    summary(l,"SD card · Slot 1"); // Donor route still copies progress back to this slot.
    press(&b,HidNpadButton_A);assert(l->settings.sdsaves);
    l->settings.standin=IZ_STANDIN_OFF;press(&b,HidNpadButton_A);assert(l->settings.sdsaves && !iz_layered_card_saves(l));
    l->settings.standin=IZ_STANDIN_ON;
    press(&b,grid_down);assert(l->cursor==IZ_LAYERED_IMPORT_ROW); // Installed-copy choice is hidden.
    press(&b,HidNpadButton_Right);assert(l->screen==IZ_LFS_SAVED_DATA);
    press(&b,HidNpadButton_A);assert(l->screen==IZ_LFS_CONFIRM_IMPORT && !jobs);
    assert(iz_layered_back(l) && l->cursor==IZ_LAYERED_IMPORT_ROW);
    assert(iz_layered_back(l) && l->screen==IZ_LFS_SETTINGS && l->cursor==IZ_LAYERED_SAVED_DATA_ROW);
    press(&b,grid_down);assert(l->cursor==IZ_LAYERED_MODS_ROW);
    press(&b,grid_down);assert(l->cursor==(switch1?IZ_LAYERED_KEEP_ROW:IZ_LAYERED_ASK_ROW));
    press(&b,grid_down);assert(l->cursor==IZ_LAYERED_SELF_ROW);
    press(&b,HidNpadButton_A);assert(l->settings.self);
    press(&b,grid_up);press(&b,grid_up);assert(l->cursor==IZ_LAYERED_MODS_ROW);
    press(&b,grid_up);assert(l->cursor==IZ_LAYERED_SAVED_DATA_ROW);press(&b,HidNpadButton_A);
    press(&b,grid_down);press(&b,grid_down);assert(l->cursor==IZ_LAYERED_SELF_SLOT_ROW);
    l->settings.self_slot=0;
    press(&b,HidNpadButton_Left);assert(l->settings.self_slot==9 && l->settings.slot==1);
    press(&b,HidNpadButton_Right);assert(!l->settings.self_slot && l->settings.sdsaves);
    l->settings.mode=IZ_DONOR_TITLE;l->settings.donor=l->id;
    summary(l,"System save · installed copy");
    press(&b,HidNpadButton_A);summary(l,"SD card · Slot 1 · installed copy");
    l->settings.self_slot=3;l->preview_ready=true;l->preview.self=true;
    summary(l,"SD card · Slot 3 · installed copy");
    press(&b,HidNpadButton_X);assert(l->screen==IZ_LFS_SETTINGS && persisted.self_slot==3 && persisted.slot==1);
    iz_layered_show(l,IZ_LFS_SAVED_DATA);l->cursor=IZ_LAYERED_SELF_SLOT_ROW;
    save_ok=false;press(&b,HidNpadButton_X);assert(l->edits.pending && l->edits.failed);
    press(&b,HidNpadButton_B); assert(!l->edits.pending && l->screen==IZ_LFS_SAVED_DATA);
    save_ok=true;
    l->nsz=false;l->settings.method=IZ_LAYERED_DIRECT;summary(l,"Direct-loader save");
}
static void gpu_settings(void) {
    Browser b = {0}; IzLayeredSession *l = &b.layered;
    l->id = 0x1000; l->cursor = IZ_LAYERED_GPU_ROW;
    l->support = (LfsSupport){.answered=1,.protocol=14,.usable=1,.ready_host_pid=5};
    assert(!iz_layered_row_visible(l, IZ_LAYERED_GPU_ROW)); // Normal launch screen
    l->settings_only = true;
    assert(iz_layered_row_visible(l, IZ_LAYERED_GPU_ROW));
    const unsigned presets[] = {32,48,64,96,128,192,256,384,512,0};
    for (unsigned i = 0; i < sizeof presets / sizeof *presets; ++i) {
        press(&b,HidNpadButton_A); assert(l->settings.gpu_mib == presets[i]);
    }
    press(&b,HidNpadButton_Left); assert(l->settings.gpu_mib == 512);
    l->settings.gpu_mib = 400; press(&b,HidNpadButton_Left); assert(l->settings.gpu_mib == 384);
    l->support.ready_host_pid=0;
    assert(iz_layered_row_visible(l, IZ_LAYERED_GPU_ROW));
    press(&b,HidNpadButton_A); assert(!l->settings.gpu_mib && !iz_layered_row_visible(l, IZ_LAYERED_GPU_ROW));
    assert(l->cursor == IZ_LAYERED_ROMFS_ROW);
    l->support.ready_host_pid=5; l->settings.method=IZ_LAYERED_DIRECT;
    assert(!iz_layered_row_visible(l, IZ_LAYERED_GPU_ROW));
}
static void external_options(void) {
    Browser b={0}; IzLayeredSession *l=&b.layered;
    l->external.title=l->id=0x1000;
    l->settings_only=true; l->metadata.kind=4; l->cursor=IZ_LAYERED_DONOR_ROW;
    l->settings.method=IZ_LAYERED_DIRECT; l->settings.slot=1;
    press(&b,HidNpadButton_L); assert(l->screen==IZ_LFS_SETTINGS);
    press(&b,grid_down);assert(l->cursor==IZ_LAYERED_SAVED_DATA_ROW);
    press(&b,HidNpadButton_A);press(&b,HidNpadButton_Right);
    summary(l,"SD card · Slot 2");
    press(&b,grid_down);assert(l->cursor==IZ_LAYERED_SLOT_ROW);
    press(&b,HidNpadButton_X);assert(persisted.slot==2 && persisted.method==IZ_LAYERED_DIRECT);
    assert(l->screen==IZ_LFS_SETTINGS && l->cursor==IZ_LAYERED_SAVED_DATA_ROW);
    l->settings.gpu_mib=96; l->cursor=IZ_LAYERED_GPU_ROW;
    press(&b,HidNpadButton_A);assert(!l->settings.gpu_mib && l->cursor==IZ_LAYERED_DONOR_ROW);
}
static void review_changes(void) {
    Browser b={.game_option=GAME_OPTION_SAVES,.layered_parent=DIALOG_OPTIONS};
    IzLayeredSession *l=&b.layered;
    l->settings_only=true;l->id=UINT64_C(0x0400000000010000);l->metadata.kind=2;
    l->settings.slot=2;l->automatic_slot_from=1;
    l->screen=IZ_LFS_SAVED_DATA;l->cursor=IZ_LAYERED_SLOT_ROW;
    unsigned prior=writes;
    press(&b,HidNpadButton_Right);assert(l->settings.slot==3 && iz_edit_dirty(l));
    press(&b,HidNpadButton_B);assert(l->edits.pending==IZ_EDIT_BACK && writes==prior);
    press(&b,HidNpadButton_B);assert(!l->edits.pending && l->settings.slot==3);
    press(&b,HidNpadButton_Left);assert(l->settings.slot==2 && !iz_edit_dirty(l));
    press(&b,HidNpadButton_B);assert(!l->edits.pending && writes==prior);
    press(&b,HidNpadButton_A);press(&b,HidNpadButton_R);
    assert(!visits && l->edits.pending==IZ_EDIT_SAVES);
    press(&b,grid_down);press(&b,HidNpadButton_A);
    assert(visits==1 && writes==prior && l->settings.slot==2 && l->automatic_slot_from==1);
    press(&b,HidNpadButton_A);press(&b,HidNpadButton_B);
    save_ok=false;press(&b,HidNpadButton_A);
    assert(l->edits.failed && l->edits.pending && l->settings.slot==3);
    save_ok=true;press(&b,HidNpadButton_A);assert(!l->edits.pending && persisted.slot==3);
    l->screen=IZ_LFS_SETTINGS;l->nsz=true;l->cursor=IZ_LAYERED_KEEP_ROW;
    press(&b,HidNpadButton_A);assert(l->keep_prepared && iz_edit_dirty(l));
    iz_layered_show(l,IZ_LFS_SAVED_DATA);l->cursor=IZ_LAYERED_SLOT_ROW;
    press(&b,HidNpadButton_A);press(&b,HidNpadButton_B);press(&b,grid_down);press(&b,HidNpadButton_A);
    assert(l->screen==IZ_LFS_SETTINGS && l->keep_prepared && l->settings.slot==3 && iz_edit_dirty(l));
    press(&b,HidNpadButton_B);press(&b,grid_down);press(&b,HidNpadButton_A);
    assert(!l->keep_prepared && !iz_edit_dirty(l));
    l->screen=IZ_LFS_DEFAULTS;strcpy(l->settings_root,"dir");
    assert(!layered_editor_input(&b,HidNpadButton_A));l->defaults.whole=true;
    press(&b,HidNpadButton_B);assert(l->edits.pending);press(&b,HidNpadButton_A);
    assert(persisted.whole && !l->edits.pending && !exits);
}
int main(void) {
    gpu_settings();check(true);check(false);external_options();assert(writes==5 && !jobs && changed); review_changes();
    puts("Saved data: real navigation, hidden installed-copy controls, preserved routes, profile binding, slot cycling, import confirmation, save/failure and Back passed.");
}
'''
with tempfile.TemporaryDirectory(prefix='brerun-save-settings-') as tmp:
    path = Path(tmp)
    (path / 'test.c').write_text(code)
    subprocess.run(['cc', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I'+str(repo/'src'), path/'test.c', '-o', path/'test'], check=True)
    subprocess.run([path/'test'], check=True)
