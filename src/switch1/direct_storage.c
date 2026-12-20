// SPDX-License-Identifier: GPL-2.0-only
// Linked into the optional Direct engine together with BreRun's settings.c.
#include "../settings.h"
#include "../layered/modsets.h"
#include <stdio.h>
#include <stdlib.h>
#include "direct_module_paths.h"

static const char *modules;
int br_select_modules(const char *id) {
    modules = NULL;
    if (!id || id[0]<'0' || id[0]>'9' || id[1]) return 0;
    modules = br_module_root((unsigned)(id[0]-'0'));
    return modules != NULL;
}

const char *br_selected_modules(void) { return modules; }

const char *br_menu;

FILE *br_open_direct_defaults(void) {
    char path[704];
    if (!br_menu || !iz_app_data_path(br_menu, "direct-defaults.cfg", path, sizeof path)) return NULL;
    return fopen(path, "r");
}

uint64_t br_expected;
int br_updates = 1;
const char *br_patch;
unsigned br_hud;
const char *br_global_menu_keys;
int br_sidebar, br_menu_enabled, br_show_panel;
static BrPerformance perf;
static uint64_t tuning_title;

// Only send fields the user changed. Startup fallbacks (for example a
// disabled FSR pool) must not quietly overwrite the saved choices.
int br_overlay_tuning(const char *const *names,const char before[][32],const char after[][32],unsigned count) {
    if (!tuning_title || !br_menu) return -1;
    BrPerformance next=perf;
    unsigned hud=br_hud;
    bool panel_changed=false;
    const char *mode=NULL;
    for (unsigned i=0;i<count;++i) {
        bool panel=!strcmp(names[i],"panel");
        if (panel) mode=after[i];
        if (!strcmp(before[i],after[i])) continue;
        if (panel) panel_changed=true;
        for (unsigned j=0;j<BR_TUNING_COUNT;++j) {
            if (strcmp(names[i],br_tuning_keys[j])) continue;
            unsigned k=0;
            if (after[i][0]) {
                for (;k<br_choices(j,true);++k) {
                    next.value[j]=k;
                    if (!strcmp(br_engine_preference(next,names[i]),after[i])) break;
                }
                if (k==br_choices(j,true)) return -1;
            }
            next.value[j]=k;
        }
    }
    // Show overlay is temporary. Only the preset belongs to the next launch.
    if (panel_changed && mode && iz_overlay_remember()) {
        if (!*mode) hud=5; // Custom fields live in the per-title panel settings.
        else if (!strcmp(mode,"full")) hud=4;
        else if (!strcmp(mode,"graphs")) hud=3;
        else if (!strcmp(mode,"compact")) hud=2;
        else if (!strcmp(mode,"fps")) hud=1;
        else return -1;
    }
    if (!br_performance_changed(next,perf) && hud==br_hud) return 0;
    if (!iz_save_direct_tuning(br_menu,tuning_title,&next,hud)) return -1;
    br_hud=hud;
    perf=next;
    return 0;
}
static bool use_dlc = true;

// A local Direct archive shares the same opt-outs as LayeredFS, even if
// a package was disabled before its first import.
bool br_addon_enabled(uint64_t game, uint64_t id) {
    char data[704], off[768];
    struct stat st;
    if (!br_menu || (game>>56)!=1 || (game & 0xfff) || !(id & 0xfff) ||
        (id & ~UINT64_C(0xfff))!=game+0x1000 ||
        !iz_game_data_path(br_menu,game,data,sizeof data)) return false;
    int n=snprintf(off,sizeof off,"%s/dlc/aoc/%016llx.off",data,(unsigned long long)id);
    return n>0 && (size_t)n<sizeof off && lstat(off,&st) && errno==ENOENT;
}
const char *br_direct_setting(const char *key) {
    if (!strcmp(key, "dlc")) return use_dlc ? "on" : "off";
    return br_engine_preference(perf,key);
}
bool br_panel_required(void) {
    return br_menu_enabled || br_show_panel || br_needs_overlay(perf);
}
static char app_data[704];
// Used by the engine's application-language request and the game's SDK binding.
extern char nx2_game_language[8];

bool br_storage(uint64_t title, char *home, size_t capacity, char *save, size_t room) {
    tuning_title=0;
    app_data[0]=0;
    if (!home || !save || room < sizeof "saves/direct/slot-9") return false;
    title &= ~UINT64_C(0xfff);
    if (!br_menu || strncmp(br_menu, "sdmc:/", 6) || (title >> 56) != 1 ||
        (br_expected && br_expected != title) || !iz_app_data_prepare(br_menu)) return false;
    char data[704], path[768];
    if (!iz_game_data_path(br_menu, title, data, sizeof data) ||
        strncmp(data,"sdmc:/",6) || strlen(data + 5) >= capacity ||
        !iz_game_layout_prepare(data) || !iz_direct_slots_ready(data) ||
        !iz_read_game_dlc(br_menu, title, &use_dlc)) return false;
    const unsigned slot = iz_game_direct_slot(br_menu, title);
    if (!slot || !iz_direct_slot_path(data, slot, path, sizeof path)) return false;
    struct stat status;
    if (lstat(path, &status)) {
        if (errno != ENOENT || !iz_select_direct_slot(br_menu,title,slot) ||
            iz_game_direct_slot(br_menu,title) != slot || mkdir(path,0777)) return false;
    } else if (!S_ISDIR(status.st_mode)) return false;
    int n = snprintf(save, room, "saves/direct/slot-%u", slot);
    if (n <= 0 || (size_t)n >= room) return false;
    strcpy(home, data + 5);
    strcpy(app_data, data);
    const IzOverlayStartup start=iz_overlay_startup(br_menu,title);
    br_menu_enabled=start.menu;
    br_global_menu_keys=br_keys_config(start.keys);
    br_show_panel=start.panel;
    br_hud=start.mode;
    perf = iz_game_performance(br_menu,title);
    br_sidebar = br_panel_required() && iz_overlay_start(br_menu,title,0);
    tuning_title=title;
    const uint64_t code = iz_game_language_code(iz_switch1_game_language(br_menu, title));
    for (unsigned i = 0; i < sizeof nx2_game_language; ++i)
        nx2_game_language[i] = (char)(code >> (8 * i));
    return true;
}

int br_mods(IzVisitModDir visit, void *ctx, char *error, size_t room) {
    if (!app_data[0] || !visit) return -1;
    return iz_modsets_inspect_roots(app_data, NULL, visit, ctx, error, room);
}
