// SPDX-License-Identifier: GPL-2.0-only
// Linked into the optional Direct engine together with BreRun's settings.c.
#ifdef __SWITCH2__
#include <switch.h>
#endif
#include "../launch_language.h"
#include "../direct_power.h"
#include "../graphics_record.h"
#include <strings.h>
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
uint64_t br_program_revision;
int br_updates = 1;
int br_safe_once;
const char *br_patch;
unsigned br_hud;
const char *br_global_menu_keys;
int br_sidebar, br_menu_enabled, br_show_panel;
static BrPerformance perf,saved_perf;
static BrPowerState br_power;
static bool auto_handheld,display_preset;
static uint64_t tuning_title;
static unsigned br_screen_mode, br_display_cap;
void br_display_changed(unsigned mode) {
    if (mode<2) __atomic_store_n(&br_screen_mode,mode+1,__ATOMIC_RELEASE);
}
bool br_power_poll(uint64_t ms) {
    if (!br_power_update(&br_power,__atomic_load_n(&br_screen_mode,__ATOMIC_ACQUIRE),ms)) return false;
    __atomic_store_n(&br_display_cap,br_power_cap(&br_power),__ATOMIC_RELEASE);
    return true;
}
int br_screen_limit(int normal) {
    const unsigned limit=__atomic_load_n(&br_display_cap,__ATOMIC_ACQUIRE);
    return limit ? (int)limit : normal;
}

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
        for (unsigned j=0;j<BR_PROFILE;++j) {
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
    // Keep the live settings separate from a parked Custom profile. The
    // panel is independent, even if both were changed in the same update.
    // A temporary mode chosen for a constrained host must not become a
    // permanent Custom setting when an unrelated HUD control changes.
    const bool persist=!display_preset && !auto_handheld && br_performance_changed(next,perf) && !br_custom_parked(saved_perf);
    if (persist) next.value[BR_PROFILE]=BR_CUSTOM;
    if ((persist || hud!=br_hud) &&
        !iz_save_direct_tuning(br_menu,tuning_title,persist ? &next : &saved_perf,hud)) return -1;
    if (persist) saved_perf=next;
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
    return br_menu_enabled || br_show_panel || br_needs_overlay(perf) ||
        (br_power.saved.value[BR_PROFILE]==BR_CUSTOM && br_power.saved.value[BR_CHARGE_CAP]);
}
static char app_data[704];

// Called once after loading main, before the engine reads display settings.
// Compare the actual host budget, not a guess based on the host generation.
// Handheld asks the game to choose its own smaller targets without reserving
// extra memory for resolution forcing, FSR, or an overlay the user disabled.
unsigned br_auto_graphics(const char *build,uint64_t host_limit) {
    if (!tuning_title || tuning_title!=br_expected || br_safe_once ||
        saved_perf.value[BR_PROFILE]!=BR_AUTO || !host_limit || (host_limit & 1023) ||
        !build || !*build || strnlen(build,65)>64 || !app_data[0]) return 0;
    BrGraphicsRecord previous;
    if (!br_graphics_latest(app_data,tuning_title,&previous) ||
        strcasecmp(previous.build,build) || host_limit/1024>previous.limit_kib) return 0;
    // Video pressure is specific to the measured budget. A different
    // host or an unconfirmed black screen must not force handheld mode.
    if (!previous.failed && !(previous.video_stalled && host_limit/1024==previous.limit_kib)) return 0;
    perf.value[BR_MODE]=1;
    auto_handheld=true;
    return previous.limit_kib;
}

// Used by the engine's application-language request and the game's SDK binding.
extern char nx2_game_language[8];
static IzGameLanguage requested_language;

// Called after reading the active layers, before resolving the guest's imports.
int br_filter_game_language(uint32_t mask) {
    IzGameLanguage effective = iz_direct_language(requested_language, mask);
    const uint64_t code = iz_game_language_code(effective);
    for (unsigned i = 0; i < sizeof nx2_game_language; ++i)
        nx2_game_language[i] = (char)(code >> (8 * i));
    return effective != requested_language;
}

bool br_storage(uint64_t title, char *home, size_t capacity, char *save, size_t room) {
    tuning_title=0;
    auto_handheld=false;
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
    saved_perf=iz_game_performance(br_menu,title);
    br_screen_mode=0;
#ifdef __SWITCH2__
    if (serviceIsActive(appletGetServiceSession_CommonStateGetter()))
        br_display_changed((unsigned)appletGetOperationMode());
#endif
    const bool safe=br_safe_once && br_expected==title;
    BrPerformance launch=br_power_begin(&br_power,safe ? (BrPerformance){0} : saved_perf,true,br_screen_mode);
    display_preset=saved_perf.value[BR_PROFILE]==BR_CUSTOM && br_performance_changed(saved_perf,launch);
    perf=br_launch_effective(launch,true);
    if (safe) br_menu_enabled=br_show_panel=0;
    br_display_cap=br_power_cap(&br_power);
    br_sidebar = br_panel_required() && iz_overlay_start(br_menu,title,0,start);
    tuning_title=br_safe_once ? 0 : title;
    requested_language = iz_switch1_game_language(br_menu, title);
    br_filter_game_language(0);
    return true;
}

int br_mods(IzVisitModDir visit, void *ctx, char *error, size_t room) {
    if (!app_data[0] || !visit) return -1;
    return iz_modsets_inspect_roots(app_data, NULL, visit, ctx, error, room);
}

const char *br_run_config(BrRun *r) {
    r->classic=1;
    r->title=br_expected;
    r->revision=br_program_revision;
    br_power_report(&br_power,r);
    return app_data;
}
