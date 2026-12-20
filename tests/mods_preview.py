from pathlib import Path
import subprocess
import argparse
import os
import shutil
import sys
import re
parser=argparse.ArgumentParser(description="Render Mods with the real C drawing functions and sample data.")
parser.add_argument('output', type=Path)
parser.add_argument('--font-dir', type=Path, help='Reuse font.h and nx2-brerun-atlas.bin')
args=parser.parse_args()
repo=Path(__file__).resolve().parents[1]
out=args.output.resolve();out.mkdir(parents=True,exist_ok=True)
if args.font_dir and 'FONT_DETAIL_OFFSET' in (args.font_dir/'font.h').read_text():
 for name in ['font.h','nx2-brerun-atlas.bin']:
  source=(args.font_dir/name).resolve()
  if source != out/name: shutil.copyfile(source,out/name)
else:
 subprocess.run([sys.executable,repo/'font.py','/usr/share/fonts/noto/NotoSans-Bold.ttf',
                 '/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc','/usr/share/fonts/noto/NotoSans-Regular.ttf',
                 out/'font.h',out/'nx2-brerun-atlas.bin'],check=True)
subprocess.run([sys.executable,repo/'icon.py',repo/'assets/icon.png',out/'icon.jpg',
                out/'nx2-brerun-icon-70.png',out/'nx2-brerun-icon-47.png'],check=True)
browser=(repo/'src/browser.c').read_text();draw=(repo/'src/layered/draw.inc').read_text()
def part(s,a,b):
 i=s.index(a); return s[i:s.index(b,i)]
helper=part(draw,'static void layered_text(', '/* Source notes may contain')
helper+="""
typedef struct {
    BrNspPlan nsp;
    BrNspSample visible_nsp_rate;
    char visible_line[512];
    unsigned seconds;
    bool back_requested;
} NspFixture;
static void preview_nsp(const NspFixture *work) {
"""+part(draw,'        rounded_panel(440,238,1040,524','        return;')+"}\n"
helper+=part(draw,'static const char *layered_donor_name(', 'static void space_cell(')
header=part(draw,'static void draw_layered(const Browser *b) {','    if (l->screen == IZ_LFS_RETURN_SELECT')
header=header.replace('draw_layered(const Browser *b)','draw_mods(const ModFixture *b)')
body=part(draw,'    if (l->screen == IZ_LFS_MOD_UPLOAD)', '    if (l->screen == IZ_LFS_MODZIP ||')

body+=part(draw,'    if (l->screen == IZ_LFS_MODS_MENU)', '    if (l->screen == IZ_LFS_DUPLICATES)')
body+=part(draw,'    if (l->screen == IZ_LFS_CHOOSE_DONOR) {', '    if (l->screen == IZ_LFS_CHOOSE_ARCHIVE || l->screen == IZ_LFS_CHOOSE_DIRECT) {')
body+='    if (l->screen == IZ_LFS_SETTINGS) {\n'+part(draw,'    text(x, GAME_MENU_CONTEXT_Y, iz_layered_kind(l)', '\n}')+'\n}\n'
foot=part(browser,'        if (b->layered.edits.pending)','        int next = shortcut(64, "B", screen ==')
foot+='if (screen == IZ_LFS_MOD_UPLOAD) { shortcut(next,"A","Open"); return; }\n'
foot+=part(browser,'        if (screen == IZ_LFS_MOD_DELETE)', '        if (screen == IZ_LFS_PREPARE_IMAGE)')
foot+=part(browser,'        if (screen == IZ_LFS_MODS_MENU)', '        if (screen == IZ_LFS_GAME_ERROR')
foot+='if (screen == IZ_LFS_SETTINGS) { next=shortcut(next,"A","Select"); shortcut(next,"X","Save & back"); }\n'
foot+='if (screen == IZ_LFS_CHOOSE_DONOR) { shortcut(next,"A","Select"); }\n'
code='''#define main unused_preview_main
#include "browser.c"
#undef main
const char *iz_ips_source(int i,bool *d) { (void)i;*d=false;return "Example.pchtxt"; }
const char *iz_ips_pack(unsigned i) { (void)i; return "Forest"; }
const char *iz_ips_linked(int i) { (void)i; return ""; }
const char *iz_ips_build(int i) { (void)i;return "B424BE150A8E7D78"; }
const char *iz_ips_name(int i) { return i==0?"Disable Dynamic Resolution":i==1?"Disable FXAA":"Improved Level of Detail"; }
bool iz_ips_on(int i) {return i!=1;}
IzIpsResult iz_ips_result(int i) {return i==1?IZ_IPS_OFF:IZ_IPS_APPLIED;}
#include "layered/session.h"
#include <assert.h>
#include "frame_copy.h"
#include "save_history_draw.inc"
#include "storage_draw.inc"
#include "nup_prepare_draw.inc"
typedef struct {
    IzLayeredSession layered;
    unsigned game_option;
    Dialog layered_parent;
    Entry options_game;
    struct { bool active; } layered_options;
} ModFixture;
static int packs; static bool dirty;
const char *iz_layered_kind(const IzLayeredSession *l) { return l->metadata.kind==2 ? "Switch 2 / LayeredFS" : "Switch 1 / LayeredFS"; }
int iz_modsets_count(void) { return packs; }
const char *iz_modset_name(int row) { return (const char*[]){"Text translation", "HD textures", "Interface", "Music pack", "Controller icons", "High contrast", "Weather"}[row % 7]; }
bool iz_modset_selected(int row) { return row != 1; }
bool iz_modsets_dirty(void) { return dirty; }
bool iz_modset_missing(int row) { return row == 5; }
'''+helper+header+body+''' }
static void collect_mods_footer(const ModFixture *b) {
    const IzLayeredScreen screen=b->layered.screen;
    footer_count=0;
    int next=b->layered.edits.pending ? 64 : shortcut(64,"B",b->layered.screen==IZ_LFS_MODSETS && dirty?"Save & back":"Back");
'''+foot+'''}
static void mods_footer(const ModFixture *b) { collect_mods_footer(b); paint_footer(); }
static void save_image(const char *root,const char *name) {
 int footer_width=0;for(unsigned i=0;i<footer_count;++i)footer_width+=shortcut_width(footer_shortcuts[i].key,footer_shortcuts[i].label);
 assert(footer_width+12*(int)(footer_count?footer_count-1:0)<=1792);
 char path[512];snprintf(path,sizeof path,"%s/%s-en.ppm",root,name);FILE *f=fopen(path,"wb");assert(f);
 fprintf(f,"P6\\n%d %d\\n255\\n",WIDTH,HEIGHT);
 for(size_t i=0;i<WIDTH*HEIGHT;++i){unsigned char rgb[]={pixels[i],pixels[i]>>8,pixels[i]>>16};fwrite(rgb,1,3,f);}fclose(f);
}
int main(int argc,char **argv){
 assert(argc==2);pixels=calloc(WIDTH*HEIGHT,sizeof *pixels);assert(pixels);
 assert(font_u32(font_find(0xb7,FOOTER_TEXT))==0xb7);
 assert(font_u32(font_find(0xe9,FOOTER_TEXT))==0xe9);
 Entry rows[]={
 {.name="Games/Switch1/Odyssey.nsz",.title="SUPER MARIO ODYSSEY",.title_id=0x0100000000010000ULL,.switch1=true,.archive=true,.layered_prepared=true,.bytes=3758096384ULL,.parts=1},
 {.name="Games/Switch1/Balatro.nsp",.title="Balatro",.title_id=0x0100000000020000ULL,.switch1=true,.archive=true,.bytes=536870912ULL,.parts=1},
 {.name="Games/Zelda.nup",.title="The Legend of Zelda",.title_id=0x0400000000030000ULL,.nup=true,.bytes=5368709120ULL,.parts=2}};
 size_t indices[]={0,1,2};Browser b={.items=rows,.count=3,.view=VIEW_LIBRARY,.host_platform=IZ_HOST_SWITCH2,.archive_indices=indices,.archive_count=3};
 // Verify both scene rendering and the final compact scanout while changing dialogs.
 b.dialog = DIALOG_TRANSFER;
 assert(draw(&b) == NULL);
 for (int y=42;y<113;++y) for (int x=64;x<1856;++x) assert(pixels[y*WIDTH+x] == pixels[y*WIDTH]);
 uint32_t logo = 0xff55aa33;
 b.brand = (Cover){.pixels=(unsigned char*)&logo,.width=1,.height=1};
 const int compact_w=1280, compact_h=720;
 uint16_t screen_x[1280];
 for (int x=0;x<compact_w;++x) screen_x[x]=x*WIDTH/compact_w;
 uint32_t *compact=calloc((size_t)compact_w*compact_h,sizeof *compact);assert(compact);
 for (int k=0;k<3;++k) {
    b.dialog=k==1 ? DIALOG_TRANSFER : DIALOG_NONE;
    const Cover *brand=draw(&b);
    copy_frame((unsigned char*)compact,compact_w*4,compact_w,compact_h,pixels,screen_x,brand);
    const int x=(BRAND_X*compact_w+WIDTH-1)/WIDTH,y=(BRAND_Y*compact_h+HEIGHT-1)/HEIGHT;
    assert((compact[y*compact_w+x]==logo) == (k!=1));
 }
 free(compact);b.brand=(Cover){0};
 draw_shortcut_title(&b.brand,"The Legend of Zelda Ocarina of Time","Starting game");
 save_image(argv[1],"iz2s-start");
 b.dialog=DIALOG_NONE;b.transfer_status=IZ_TRANSFER_READY;draw(&b);save_image(argv[1],"library-actions");
 b.transfer_status=IZ_TRANSFER_RECEIVING;b.received=42;b.total=100;draw(&b);save_image(argv[1],"library-actions-transferring");
 b.transfer_status=IZ_TRANSFER_READY;
 b.host_platform=IZ_HOST_SWITCH2;b.card_ready=true;b.quick_layered=true;b.host_graphics=64;
 b.card_details=(IzGameCardDetails){.route_known=true,.direct=true,.route="Direct  /  Slot 1",.accounts="One player",.mods="Mods: none selected"};
 b.card_details.graphics=(BrGraphicsHistory){.observed=88,.recorded_limit=320,.recorded=true};
 draw(&b);save_image(argv[1],"play-switch1");
 b.host_graphics=320;
 b.host_platform=IZ_HOST_SWITCH1;
 draw(&b);save_image(argv[1],"play-switch1-preferred");
 b.selected=2;
 draw(&b);save_image(argv[1],"play-blocked");
 b.host_platform=IZ_HOST_SWITCH2;b.host_graphics=128;b.card_details=iz_direct_card();
 draw(&b);save_image(argv[1],"play-switch2");
 b.card_details=(IzGameCardDetails){.route_known=true,.route="LayeredFS  /  Slot 2",.mods="Mods: none selected"};
 draw(&b);save_image(argv[1],"play-switch2-layered");
 b.card_ready=b.quick_layered=false;b.selected=0;
 b.dialog=DIALOG_GLOBAL_SETTINGS;b.global_settings.language=IZ_LANGUAGE_ENGLISH_US;b.global_settings.save_slot=1;
 b.global_settings.in_game_menu=true;b.global_settings.remember_overlay=true;b.original_global_settings=b.global_settings;
 b.global_setting=GLOBAL_SHORTCUT;draw(&b);save_image(argv[1],"menu-keys");
 b.global_setting=GLOBAL_PATHS;draw(&b);save_image(argv[1],"menu-lower");
 b.global_setting=GLOBAL_GAME_MENU;draw(&b);save_image(argv[1],"global-direct");
 b.global_setting=GLOBAL_HUD;draw(&b);save_image(argv[1],"global-hud");
 b.global_setting=GLOBAL_LANGUAGE;draw(&b);save_image(argv[1],"global-settings");
 b.global_setting=GLOBAL_HOME_MODS;draw(&b);save_image(argv[1],"global-settings-mods");
 b.dialog=DIALOG_GLOBAL_LANGUAGE;draw(&b);save_image(argv[1],"global-language");
 b.dialog=DIALOG_CONFIRM_GLOBAL;draw(&b);save_image(argv[1],"global-confirm");
 b.dialog=DIALOG_SETTINGS;b.game_setting=GAME_SETTING_HUD;b.settings.language=IZ_LANGUAGE_DEFAULT;b.settings.room=1024;
 b.game_setting=GAME_SETTING_MENU;draw(&b);save_image(argv[1],"game-menu");
 b.game_setting=GAME_SETTING_HUD;draw(&b);save_image(argv[1],"game-settings");
 b.options_game=rows[1];b.selected=1;b.game_setting=GAME_SETTING_PERFORMANCE;
 draw(&b);save_image(argv[1],"direct-settings");
 b.dialog=DIALOG_PERFORMANCE;b.perf_cursor=BR_FSR+1;
 draw(&b);save_image(argv[1],"performance-switch1");
 b.perf_cursor=BR_RENDER;
 draw(&b);save_image(argv[1],"performance-render");
 b.settings.performance.value[BR_RENDER]=8;draw(&b);save_image(argv[1],"performance-render-high");
 b.settings.performance.value[BR_RENDER]=0;
 b.options_game=rows[2];b.selected=2;b.perf_cursor=BR_BOOST;
 draw(&b);save_image(argv[1],"performance-switch2");
 b.dialog=DIALOG_SETTINGS;b.game_setting=GAME_SETTING_HUD;b.settings.hud=3;
 draw(&b);save_image(argv[1],"performance-hud");
 b.settings.hud=0;b.selected=0;b.options_game=rows[0];
 b.dialog=DIALOG_OPTIONS;b.options_game=rows[0];b.game_option=GAME_OPTION_LAUNCH;draw(&b);save_image(argv[1],"game-options");
 b.game_options_tools=true;b.game_option=GAME_OPTION_DIAGNOSTICS;draw(&b);save_image(argv[1],"game-maintenance");b.game_options_tools=false;
 b.dialog=DIALOG_DIAGNOSTICS;draw(&b);save_image(argv[1],"diagnostics");
 b.dialog=DIALOG_CONFIRM_SETTINGS;draw(&b);save_image(argv[1],"game-confirm");
 strcpy(b.save_title,rows[0].title);b.switch_save_count=2;
 strcpy(b.switch_saves[0].label,"LayeredFS slot 1");strcpy(b.switch_saves[0].path,"sdmc:/iz2s/modules/nx2-brerun-test/contents/0100000000010000/saves/slot-1");
 strcpy(b.switch_saves[1].label,"LayeredFS slot 2");strcpy(b.switch_saves[1].path,"sdmc:/iz2s/modules/nx2-brerun-test/contents/0100000000010000/saves/slot-2");
 b.dialog=DIALOG_SWITCH_SAVES;draw(&b);save_image(argv[1],"save-slots");
 strcpy(b.save_title,"The Legend of Zelda: Ocarina of Time");
 b.direct_slot=1;b.direct_cursor=1;b.direct_present=1u<<1;
 strcpy(b.switch_saves[0].label,"Direct slot 1  /  Active");
 strcpy(b.switch_saves[0].path,"sdmc:/iz2s/modules/nx2-brerun-test/contents/0400486024DEC000/saves/direct/slot-1");
 b.switch_save_count=1;draw(&b);save_image(argv[1],"direct-saved-data");
 b.slot_removal=(SaveSlotRemoval){.phase=SLOT_CONFIRM,.direct=true,.number=1};
 strcpy(b.slot_removal.path,b.switch_saves[0].path);
 draw(&b);save_image(argv[1],"delete-direct-slot");
 b.slot_removal=(SaveSlotRemoval){0};
 b.dialog=DIALOG_DIRECT_SLOT;draw(&b);save_image(argv[1],"direct-slots");
 b.direct_cursor=9;draw(&b);save_image(argv[1],"direct-slots-last");
 b.switch_saves_loading=true;draw(&b);save_image(argv[1],"direct-slot-saving");b.switch_saves_loading=false;

 b.dialog=DIALOG_SAVE_HISTORY;b.history_slot=b.history_active=1;b.history.retired_folder=true;
 draw_save_history(&b);draw_footer(&b);save_image(argv[1],"history-review-empty");
 IzSaveGeneration sample_history[8]={0};
 for(int i=0;i<8;i++){snprintf(sample_history[i].name,sizeof sample_history[i].name,"%016x-000",8-i);sample_history[i].created=1735600000-i*3600;}
 b.history.count=8;b.history.items=sample_history;
 draw_save_history(&b);draw_footer(&b);save_image(argv[1],"history-review");
 b.history=(IzSaveHistory){0};
 b.dialog=DIALOG_SAVE_HISTORY;b.history_policy=true;b.history_slot=b.history_active=1;
 draw_save_history(&b);draw_footer(&b);save_image(argv[1],"save-history-policy");b.history_policy=false;
 b.dialog=DIALOG_STORAGE;b.storage.free_known=true;b.storage.available=UINT64_C(180)*1024*1024*1024;
 for(unsigned i=0;i<IZ_STORAGE_GROUPS;++i){b.storage.groups[i].bytes=(i+1)*UINT64_C(12345678);b.storage.groups[i].files=(i+1)*12;}
 b.storage.groups[IZ_STORAGE_CACHE].incomplete=true;
 strcpy(b.storage_check.message,"Some files could not be read. Check the SD card.");
 draw_storage(&b);draw_footer(&b);save_image(argv[1],"storage");
 b.storage_check.message[0]=0;
 b.options_game=rows[2];b.options_game.nup_addons=NUP_ADDONS_PRESENT;
 b.game_option=GAME_OPTION_MODS;b.dialog=DIALOG_OPTIONS;draw(&b);save_image(argv[1],"game-content");
 b.options_game=rows[0];b.dialog=DIALOG_IPS;ips_menu.count=3;ips_menu.cursor=4;draw(&b);save_image(argv[1],"ips-content");
 b.ips_ftp=true;strcpy(ips_menu.address,"ftp://10.42.0.20:1425");ips_menu.completed=2;
 ips_menu.status=(IzModFtpStatus){.clients=1,.received=524288};draw(&b);save_image(argv[1],"ips-ftp");b.ips_ftp=false;
 b.dialog=DIALOG_GRAPHICS_REPORT;strcpy(b.graphics_game,"SUPER MARIO ODYSSEY");
 strcpy(b.direct_note,"The last Direct launch ran out of graphics memory on a 64 MiB host. Try a game with a higher graphics limit.");
 draw(&b);save_image(argv[1],"graphics-report");
 b.options_game=rows[2];b.options_game.nup_addons=NUP_ADDONS_PRESENT;b.dialog=DIALOG_OPTIONS;
 b.game_option=GAME_OPTION_ADDONS;b.dlc_loaded=true;b.dlc_enabled=true;draw(&b);save_image(argv[1],"game-dlc");
 b.options_game.nup=false;b.options_game.loose=true;b.dlc_enabled=false;draw(&b);save_image(argv[1],"game-dlc-prepared");
 b.options_game=rows[2];b.options_game.nup_addons=NUP_ADDONS_PRESENT;
 b.dialog=DIALOG_NUP_PLAY;b.quick_layered=true;b.nup_play_cursor=NUP_PLAY_DEFAULT;
 draw_background(false);draw_nup_play(&b);draw_footer(&b);save_image(argv[1],"nup-play-options");
 b.dialog=DIALOG_OPTIONS;b.game_option=GAME_OPTION_LAUNCH;b.view=VIEW_LIBRARY;
 b.options_game.title_id=UINT64_C(0x0400486024dec000);b.options_game.nup=true;
 draw(&b);save_image(argv[1],"kaihen-options");
 b.iz2s_menu=true;b.shortcut_published=true;b.game_option=GAME_OPTION_IZ2S;
 strcpy(b.shortcut_status,"Published to IZ2S · Unverified");
 draw(&b);save_image(argv[1],"iz2s-shortcut");
 b.iz2s_menu=false;b.options_game=rows[2];
 b.dialog=DIALOG_NUP_PREPARE;b.nup_entry=b.options_game;b.nup_intent=NUP_INTENT_PLAY;
 b.nup_needed=UINT64_C(5368709120);b.nup_free=UINT64_C(16944988160);b.nup_free_known=true;b.nup_ready=true;
 strcpy(b.nup_source,"sdmc:/Games/Zelda.nup");strcpy(b.nup_target,"sdmc:/nx2/games/0400000000030000");
 draw_background(false);draw_nup_prepare(&b);draw_footer(&b);save_image(argv[1],"nup-prepare-and-play");
 b.nup_ready=false;b.nup_host_unavailable=true;b.nup_check_retry=true;
 strcpy(b.nup_message,"LayeredFS is disabled in this session. Check kaihen/config/kaihen.ini.");
 draw_background(false);draw_nup_prepare(&b);draw_footer(&b);save_image(argv[1],"nup-direct-fallback");
 b.options_game=rows[0];b.dialog=DIALOG_ARCHIVES;
 b.content_catalog=false;draw(&b);save_image(argv[1],"source-archives");
 ModFixture m={0};m.layered.nsz=true;m.layered.settings_only=true;strcpy(m.layered.name,rows[0].title);strcpy(m.layered.data,"sdmc:/iz2s/modules/nx2-brerun-test/contents/0100000000010000");
 m.layered.screen=IZ_LFS_SETTINGS;m.layered.id=rows[0].title_id;m.layered.support.usable=true;
 m.layered.settings.sdsaves=true;m.layered.settings.slot=1;m.layered.separate_saves=m.layered.separate_mods=true;m.layered.cursor=IZ_LAYERED_DONOR_ROW;
 strcpy(m.layered.folder,"sdmc:/prepared/game");draw_background(false);draw_mods(&m);mods_footer(&m);save_image(argv[1],"launch-settings");
 ModFixture external=m;
 external.layered.nsz=false;external.layered.external.title=external.layered.id;external.layered.folder[0]=0;
 external.layered.metadata.kind=1;external.layered.settings.method=IZ_LAYERED_DIRECT;
 external.layered.support=(LfsSupport){.answered=1,.usable=1,.protocol=14,.ready_host_pid=5};
 draw_background(false);draw_mods(&external);mods_footer(&external);save_image(argv[1],"external-settings");
 ModFixture native=m;
 native.layered.id=UINT64_C(0x04008E001F098000);
 native.layered.nsz=false;native.layered.prepared_switch2=true;native.layered.metadata.kind=2;
 native.layered.screen=IZ_LFS_CHOOSE_DONOR;native.layered.cursor=4;native.layered.donor_count=4;
 strcpy(native.layered.name,"Sample Switch 2 game");
 for(int i=0;i<4;i++){
  native.layered.donors[i]=UINT64_C(0x0400000000001000)+0x1000*i;
  snprintf(native.layered.donor_names[i],80,"Installed game %d",i+1);
  native.layered.donor_users[i]=(LfsStartupUser){.read=i<3,.mode=i,.recommended=i==0,.current=i==0,.family=LFS_FAMILY_NATIVE};
 }
 native.layered.settings.mode=IZ_DONOR_TITLE;native.layered.settings.donor=native.layered.donors[0];
 draw_background(false);draw_mods(&native);mods_footer(&native);save_image(argv[1],"native-donors");
 native.layered.preview.game_logo=BR_LOGO_AUTO;
 native.layered.donor_users[0].logo=BR_LOGO_MANUAL;
 native.layered.donor_users[0].recommended=false;
 native.layered.cursor=IZ_DONOR_TITLE;
 draw_background(false);draw_mods(&native);mods_footer(&native);save_image(argv[1],"donor-logo");
 native.layered.preview.game_logo=BR_LOGO_UNKNOWN;
 native.layered.donor_count=36;native.layered.cursor=7;
 native.layered.donor_users[0].recommended=native.layered.donor_users[0].current=false;
 native.layered.donor_users[0].low_memory=true;
 native.layered.settings.pinned_donor=true;
 const char *donors[]={"Hogwarts Legacy","Cyberpunk 2077: Ultimate Edition","The Witcher 3: Wild Hunt — Remastered","Donkey Kong Bananza","Current game","Another game"};
 for(int i=0;i<6;i++)strcpy(native.layered.donor_names[i],donors[i]);
 native.layered.donors[4]=UINT64_C(0x010013c00e930000);
 native.layered.donor_users[4]=(LfsStartupUser){.current=1,.family=LFS_FAMILY_EDITION};
 native.layered.donor_users[5]=(LfsStartupUser){.family=LFS_FAMILY_SWITCH1,.blocked=LFS_DONOR_PLATFORM};
 draw_background(false);draw_mods(&native);mods_footer(&native);save_image(argv[1],"donor-catalog");
 m.layered.screen=IZ_LFS_SAVED_DATA;m.layered.cursor=IZ_LAYERED_SLOT_ROW;
 draw_background(false);draw_mods(&m);mods_footer(&m);save_image(argv[1],"saved-data");
 ModFixture pending=m;
 pending.layered.edits.saves=(IzSettingsDraft){.settings=pending.layered.settings,.active=true};
 pending.layered.settings.slot=2;pending.game_option=GAME_OPTION_SAVES;pending.layered_parent=DIALOG_OPTIONS;
 pending.options_game=rows[0];
 draw_background(false);draw_mods(&pending);mods_footer(&pending);save_image(argv[1],"saved-data-edited");
 pending.layered.edits.pending=IZ_EDIT_BACK;
 draw_background(false);draw_mods(&pending);mods_footer(&pending);save_image(argv[1],"saved-data-confirm");
 pending.layered.edits.failed=true;
 draw_background(false);draw_mods(&pending);mods_footer(&pending);save_image(argv[1],"saved-data-failed");
 m.layered.settings.self=true;m.layered.cursor=IZ_LAYERED_SELF_SLOT_ROW;
 draw_background(false);draw_mods(&m);mods_footer(&m);save_image(argv[1],"saved-data-installed");
 m.layered.settings.self=false;m.layered.settings.sdsaves=false;m.layered.cursor=IZ_LAYERED_SD_ROW;
 draw_background(false);draw_mods(&m);mods_footer(&m);save_image(argv[1],"saved-data-donor");
 m.layered.settings.sdsaves=true;
 m.layered.mods_loaded=true;m.layered.atmosphere=(IzAtmosphereMods){.program=rows[0].title_id,.enabled=true,.romfs=true};
 for(int n=0;n<7;++n){m.layered.screen=n==6?IZ_LFS_MODS_MENU:IZ_LFS_MODSETS;packs=n==0?0:n==4?10:3;dirty=n==3;m.layered.cursor=n==2?3:n==4?8:n==6?IZ_MODS_PATCHES:0;m.layered.mods_loaded=n!=5;
 draw_background(false);draw_mods(&m);mods_footer(&m);save_image(argv[1],(const char*[]){"mods-atmosphere-only","mod-sets","mods-source","mods-unsaved","mods-page2","mods-unavailable","mods-more"}[n]);}

 m.layered.screen=IZ_LFS_MOD_UPLOAD;m.layered.cursor=0;
 draw_background(false);draw_mods(&m);mods_footer(&m);save_image(argv[1],"add-mods");
 m.layered.screen=IZ_LFS_MOD_DELETE;strcpy(m.layered.mod_removal.name,"Text translation");m.layered.mod_removal.files=12;m.layered.mod_removal.bytes=7543210;
 draw_background(false);draw_mods(&m);mods_footer(&m);save_image(argv[1],"mod-delete-confirm");
 b.dialog=DIALOG_TRANSFER;b.transfer_mods=true;strcpy(b.transfer_game,"SUPER MARIO ODYSSEY");strcpy(b.transfer_directory,"SD:/iz2s/modules/nx2-brerun-test/contents/0100000000010000/mods");
 strcpy(b.address,"http://10.42.0.20:38617");strcpy(b.code,"0042");
 for(int state=0;state<6;++state){
 b.transfer_status=(IzTransferStatus[]){IZ_TRANSFER_READY,IZ_TRANSFER_RECEIVING,IZ_TRANSFER_INTERRUPTED,IZ_TRANSFER_INSTALLED,IZ_TRANSFER_INSTALLING,IZ_TRANSFER_INSTALL_ERROR}[state];
 b.received=state>=3?256000000:state?123456780:0;b.total=state?256000000:0;
 b.transfer_speed=8900000;b.transfer_eta=15;
 b.transfer_queue.count=state?5:0;
 for(unsigned i=0;i<b.transfer_queue.count;++i){snprintf(b.transfer_queue.items[i].name,IZ_TRANSFER_NAME_CAP,"%s.zip",iz_modset_name(i));b.transfer_queue.items[i].size=256000000;b.transfer_queue.items[i].state=i?IZ_QUEUE_WAITING:state==3?IZ_QUEUE_INSTALLED:state==4?IZ_QUEUE_INSTALLING:state==5?IZ_QUEUE_FAILED:state==2?IZ_QUEUE_PAUSED:IZ_QUEUE_RECEIVING;}b.transfer_job=(state==1||state==2)?1:0;
 strcpy(b.transfer_install_message,"The ZIP layout or TitleID does not match this game.");
 strcpy(b.transfer_name,state?"Text translation.zip":"");draw(&b);
 save_image(argv[1],(const char*[]){"mods-upload-ready","mods-upload","mods-upload-paused","mods-upload-done","mods-upload-installing","mods-upload-error"}[state]);}
 b.transfer_queue_page=1;draw(&b);save_image(argv[1],"mods-upload-queue-page2");b.transfer_queue_page=0;
 b.transfer_mods=false;strcpy(b.transfer_directory,"SD:/Games/");b.transfer_queue.count=0;
 b.dialog=DIALOG_TRANSFER;strcpy(b.address,"http://10.42.0.20:38617");strcpy(b.code,"4821");
 b.transfer_status=IZ_TRANSFER_RECEIVING;b.received=12345678;b.total=256000000;strcpy(b.transfer_name,"Super Mario Odyssey.nsp");
 draw(&b);save_image(argv[1],"rom-upload");
 b.dialog=DIALOG_OPTIONS;b.game_option=GAME_OPTION_UPDATES;b.options_game=rows[1];draw(&b);save_image(argv[1],"game-options-direct1");
 b.game_option=GAME_OPTION_DIRECT1;draw(&b);save_image(argv[1],"direct-nsp");
 b.host_platform=IZ_HOST_SWITCH1;draw(&b);save_image(argv[1],"direct-host");
 b.host_platform=IZ_HOST_SWITCH2;b.options_game=rows[0];draw(&b);save_image(argv[1],"direct-nsz");
 b.dialog=DIALOG_NSP;b.layered_work.entry=rows[0];
 BrNspPlan *plan=&b.layered_work.nsp;
 strcpy(plan->game.target,"Game.nsp");strcpy(plan->update.target,"Update.nsp");
 plan->game.split=true;plan->space_known=true;plan->available=12ULL<<30;
 plan->game.size=3751207164ULL;plan->game.package.bytes=5600000000ULL;plan->update.package.bytes=400000000;
 plan->required=6000000000ULL;
 NspFixture meter={.nsp=*plan,.visible_nsp_rate={.percent=64,.mib_s=12.3,.eta=187,.stamp_ns=217000000000ULL},
     .visible_line="Step 4/4   ·   Checking game   ·   1.2 GiB of 5.2 GiB",.seconds=217};
 draw(&b);save_image(argv[1],"nsp-space");
 b.dialog=DIALOG_NONE; draw(&b); preview_nsp(&meter);save_image(argv[1],"nsp-progress");
 b.dialog=DIALOG_NSP;
 plan->available=1ULL<<30;draw(&b);save_image(argv[1],"nsp-short");
 plan->finished=plan->game.verified=plan->update.verified=true;
 strcpy(plan->game.source,"Game.nsz");strcpy(plan->update.source,"Update.nsz");
 plan->update.size=239000000;
 draw(&b);save_image(argv[1],"nsp-keep");
 plan->game.verified=false;draw(&b);save_image(argv[1],"nsp-keep-update");
 plan->game.verified=true;plan->update.verified=false;draw(&b);save_image(argv[1],"nsp-keep-game");
 b.dialog=DIALOG_DIRECT_NOTE;strcpy(b.direct_note,"For first setup, hold R while opening a Switch 1 game. Open BreRun and try Direct again.");
 draw(&b);save_image(argv[1],"direct-setup");
 b.options_game=rows[1];b.dialog=DIALOG_OPTIONS;b.game_option=GAME_OPTION_UPDATES;
 b.dialog=DIALOG_SWITCH_CONTENT;b.switch_update_toggle=true;b.switch_update_enabled=true;
 b.switch_update_bytes=1048576;b.switch_update_version=196608;b.switch_update_imported=true;
 strcpy(b.switch_update_display_version,"1.3.0");
 memset(&content_menu,0,sizeof content_menu);
 content_menu.direct=true;content_menu.direct_on=true;content_menu.unlocked=true;
 content_menu.patches.count=2;content_menu.patches.active=1;content_menu.copies[0]=2;
 content_menu.patches.rows[0]=(IzUpdateRow){.enabled=true,.path="sdmc:/Games/Balatro.nsp.update.nsp"};
 content_menu.patches.rows[1]=(IzUpdateRow){.enabled=true,.path="sdmc:/Games/.packages/Balatro [0100000000020800][v65536].nsp"};
 content_menu.versions[0]=(ContentVersion){.version=196608,.display="1.3.0"};
 content_menu.versions[1]=(ContentVersion){.version=65536,.display="1.1.0"};
 content_menu.files.count=3;content_menu.files.active=1;content_menu.members[0]=3;content_menu.members[1]=4;
 content_menu.files.rows[0]=(IzUpdateRow){.enabled=true,.path="sdmc:/Games/Switch1/.packages/Balatro/Balatro [0100CD801CE5E800][v196608].nsp"};
 content_menu.files.rows[1]=(IzUpdateRow){.path="sdmc:/Games/Switch1/.packages/Balatro/Balatro [0100CD801CE5E800][v196608].nsz"};
 content_menu.patches.rows[0]=content_menu.files.rows[0];
 content_menu.list.count=2;
 content_menu.list.rows[0]=(IzDlcRow){.name="Card pack",.enabled=true,.prepared=true,.id=0x0100000000021001ULL};
 content_menu.list.rows[1]=(IzDlcRow){.name="Bonus art",.enabled=false,.id=0x0100000000021002ULL};
 draw(&b);save_image(argv[1],"game-update");
 content_menu.manage=true;draw(&b);save_image(argv[1],"manage-copies");content_menu.manage=false;
 content_menu.removal=(ContentRemoval){.index=1,.count=2,.patch=true,.id=196608,.bytes=387973120,.parts=1,
 .path="sdmc:/Games/Switch1/.packages/Balatro/Balatro [0100CD801CE5E800][v196608].nsz"};
 content_menu.action=CONTENT_CONFIRM;draw(&b);save_image(argv[1],"delete-update");
 content_menu.action=CONTENT_EDIT;content_menu.cursor=2;draw(&b);save_image(argv[1],"game-dlc-direct1");
 content_menu.cursor=0;content_menu.unlocked=false;content_menu.patches.active=0;
 content_menu.patches.rows[0].enabled=content_menu.patches.rows[1].enabled=false;
 b.switch_update_enabled=false;b.switch_update_imported=false;draw(&b);save_image(argv[1],"game-update-off");
 content_menu.direct=false;content_menu.patches.count=0;content_menu.unlocked=true;
 b.switch_update_enabled=true;b.switch_update_toggle=false;b.switch_update_embedded=true;b.switch_update_name[0]=0;b.switch_update_bytes=0;
 draw(&b);save_image(argv[1],"game-update-embedded");
 b.options_game=rows[0];b.switch_update_toggle=true;b.switch_update_embedded=false;
 content_menu.patches.count=1;content_menu.patches.active=1;content_menu.patches.rows[0].enabled=true;
 strcpy(content_menu.patches.rows[0].path,"sdmc:/Games/Odyssey.nsz.update.nsz");
 content_menu.copies[0]=1;content_menu.versions[0].display[0]=0;draw(&b);save_image(argv[1],"game-update-version-unavailable");
 content_menu.versions[0].version=0;content_menu.unlocked=false;strcpy(b.switch_update_error,"Could not verify this update. Check that all parts are present.");
 draw(&b);save_image(argv[1],"game-update-unreadable");
 memset(&content_menu,0,sizeof content_menu);
 b.switch_update_error[0]=0;draw(&b);save_image(argv[1],"game-update-none");
 free(pixels);return 0;}
'''
(out/'preview.c').write_text(code)
stb=Path(os.environ.get('IZ2S_STB_INCLUDE',repo.parents[1]/'modules/kaihen-sd-loader/vendor/seedswap/seedswap/source/vendor'))
version=re.search(r'^version=(\S+)$',(repo/'build.sh').read_text(),re.M).group(1)
subprocess.run(['cc','-std=gnu11','-O2','-DIZ_PREVIEW','-DIZ_DIRECT_ENGINE','-DIZ_NUP_TITLE="NX2 BreRun"',f'-DIZ_NUP_VERSION="{version}"','-I'+str(repo/'src'),'-I'+str(out),'-isystem',str(stb),'-ffunction-sections','-fdata-sections',out/'preview.c',*[repo/'src'/n for n in ['archive_inventory.c','library_cache.c','cover.c','settings.c','launch_error.c','switch_archive.c','nup_parts.c','nup.c','nup_lz4b.c','font_atlas.s']],'-Wa,-I'+str(out),'-Wl,--gc-sections','-lzstd','-lm','-o',out/'preview'],check=True)
subprocess.run([out/'preview',out],check=True)
from PIL import Image
for p in out.glob('*.ppm'):
 with Image.open(p) as im: im.save(p.with_suffix('.png'))
print(out)
