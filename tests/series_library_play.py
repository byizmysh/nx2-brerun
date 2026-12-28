"""Exercise the actual library hotkey, availability and one-shot dispatch without console services."""
from pathlib import Path
import subprocess, tempfile
root=Path(__file__).resolve().parents[1]
c=(root/'src/browser.c').read_text()
def section(start,end):
 a=c.index(start)
 return c[a:c.index(end,a)]
code=r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "library_cache.h"
#include "switch_archive.h"
#include "sd_image_name.h"
#include "game_card.h"
#define IZ_DIRECT_ENGINE
typedef IzLibraryEntry Entry;
enum { IZ_HOST_UNKNOWN,IZ_HOST_SWITCH1,IZ_HOST_SWITCH2 };
''' + section('typedef enum { VIEW_LIBRARY','enum { DIAG_IMAGE') + r'''
typedef struct {
    View view;
    Dialog dialog,profile_launch_return;
    bool recovery_retry,quick_layered,card_ready,scanning,options_from_layered,archive_return;
    bool direct_launch_retry,direct_error_log,direct_retry_has_profile;
    int host_platform;
    struct { bool active; } layered_options;
    struct { char path[64]; } launch_focus;
    Entry *items,options_game;
    size_t selected,count;
    IzGameCardDetails card_details;
    struct { bool layered1,route_error; } original_global_settings;
} Browser;
typedef struct { int coordinator; } Scan;
static int d1,d2,l1,l2,invalidations,notes;
static void open_layered(Browser *b,const char *self,const char *path,const Entry *game,bool settings) {
 assert(game==&b->items[b->selected] && *self && !settings && !strncmp(path,"sdmc:/Games/",12));
 ++l1;
}
static void try_layered_once(Browser *b,const char *self,const Entry *e) {
 assert(e==&b->items[b->selected] && *self); ++l2;
}
static void start_direct1(Browser *b,const char *self) {
 assert(*self && !strcmp(b->options_game.name,b->items[b->selected].name));
 assert(!b->direct_launch_retry && !b->layered_options.active && !b->launch_focus.path[0]);
 assert(b->dialog==DIALOG_NONE && !b->options_from_layered); ++d1;
}
static void invalidate_library_scan(int v) {assert(v==4);++invalidations;}
static const char *view_path(Browser *b) {(void)b;return "sdmc:/";}
static bool queue_direct(Browser *b,const char *self,const char *path,uint64_t id,const uint64_t *profile) {
 assert(id==b->items[b->selected].title_id && *self && !strcmp(path,"sdmc:/Games/test.nup") && !profile);
 ++d2;return true;
}
static void notice(Browser *b,const char *msg) {(void)b;assert(msg);++notes;}
''' + section('static bool game_is_switch2(', 'static bool game_option_on_page(') + section('static bool quick_layered_game(', 'static bool can_retry_layered(') + section('static bool join_path(', 'static void read_game_text(')
code+=(root/'src/library_play.inc').read_text().split('// Leave the bottom')[0]
code+=r'''
#include "library_play_input.inc"
int main(void) {
 Entry games[]={{.title_id=0x0100000000010000ULL,.name="Games/test.nsp",.switch1=true,.archive=true},
                {.title_id=0x0400000000020000ULL,.name="Games/test.nup",.nup=true}};
 Browser b={.items=games,.count=2,.scanning=true,.host_platform=IZ_HOST_SWITCH2,.quick_layered=true,
            .options_from_layered=true,.direct_launch_retry=true,.layered_options.active=true,.launch_focus.path="old"};
 Scan scan={4};
 assert(suggest_switch1_host(&b,games) && !host_blocks_game(&b,games));
 assert(!suggest_switch1_host(&b,games+1));
 games[0].switch2_edition=true;assert(!suggest_switch1_host(&b,games));games[0].switch2_edition=false;
 games[0].incomplete=true;assert(!suggest_switch1_host(&b,games));games[0].incomplete=false;
 b.host_platform=IZ_HOST_UNKNOWN;assert(!suggest_switch1_host(&b,games));b.host_platform=IZ_HOST_SWITCH2;
 #define ALT library_alternative(&b,&games[b.selected])
 #define GO play_alternative(&b,&scan,"self")
 games[0].arm32=true;
 assert(ALT==PLAY_ONLY && !suggest_switch1_host(&b,games) && !play_primary_direct1(&b,"self",games)); GO;
 games[0].arm32=false;
 assert(ALT==PLAY_LAYERED1); assert(play_primary_direct1(&b,"self",&games[0])); GO;
 b.host_platform=IZ_HOST_SWITCH1; assert(!suggest_switch1_host(&b,games)); assert(ALT==PLAY_LAYERED1); assert(play_primary_direct1(&b,"self",&games[0])); GO;
 b.recovery_retry=true;assert(ALT==PLAY_ONLY);GO;
 b.recovery_retry=false;games[0].incomplete=true;assert(ALT==PLAY_ONLY);GO;
 games[0].incomplete=false;games[0].switch2_edition=true;assert(ALT==PLAY_ONLY);GO;
 games[0].switch2_edition=false;games[0].switch1=false;games[0].loose=true;games[0].layered_only=true;
 assert(ALT==PLAY_LAYERED1);assert(play_primary_direct1(&b,"self",&games[0]));GO;
 b.original_global_settings.layered1=true;
 assert(ALT==PLAY_DIRECT1);GO;
 assert(b.original_global_settings.layered1);
 b.original_global_settings.route_error=true;
 assert(ALT==PLAY_ONLY);GO;
 b.original_global_settings.route_error=false;
 b.selected=1;assert(ALT==PLAY_ONLY);GO;
 b.host_platform=IZ_HOST_SWITCH2;games[1].needs_exefs=true;
 assert(ALT==PLAY_ONLY && library_needs_details(&b,games+1));GO;
 games[1].needs_exefs=false;assert(ALT==PLAY_READING);GO;
 b.card_ready=true;assert(ALT==PLAY_ONLY);GO;
 b.card_details=iz_direct_card();assert(ALT==PLAY_LAYERED2);GO;
 b.card_details.direct=false;assert(ALT==PLAY_DIRECT2);GO;
 b.recovery_retry=true;assert(ALT==PLAY_ONLY);GO;
 b.recovery_retry=false;b.dialog=DIALOG_SETTINGS;assert(ALT==PLAY_ONLY);GO;
 b.dialog=DIALOG_NONE;b.view=VIEW_FILES;assert(ALT==PLAY_ONLY);GO;
 b.view=VIEW_LIBRARY;b.quick_layered=false;assert(ALT==PLAY_ONLY);GO;
 b.selected=2;GO;
 assert(l1==3 && d1==4 && d2==1 && l2==1 && invalidations==6 && notes==1);
 puts("PASS primary settings preserved, ZL for both hosts and either Switch 2 preference, blocked and stale cases");
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d)/'play.c'
 p.write_text(code)
 subprocess.run(['cc','-std=gnu11','-O1','-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-I'+str(root/'src'),str(p),*[root/'src'/f for f in ('switch_archive.c','library_cache.c','nup.c','nup_parts.c','nup_lz4b.c')],'-lzstd','-o',p.with_suffix('')],check=True)
 subprocess.run([p.with_suffix('')],check=True)
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-I'+str(root/'src'),root/'tests/host_graphics.c','-o',Path(d)/'budget'],check=True)
 subprocess.run([Path(d)/'budget'],check=True)
