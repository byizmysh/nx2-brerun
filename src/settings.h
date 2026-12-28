#ifndef IZ_SETTINGS_H
#define IZ_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "direct_performance.h"
#include "menu_keys.h"

/* Publish a completed config file on FAT, retaining a recovery copy between renames. */
bool iz_finish_config(const char *path, const char *previous, const char *temporary, bool active, bool ok);
/* For checked settings that can recover from a damaged primary after a successful write. */
bool iz_finish_config_retained(const char *path, const char *previous, const char *temporary, bool active, bool ok);

#define IZ_SPORTS_RESORT_TITLE_ID UINT64_C(0x04008e001f098000)
#define IZ_OCARINA_TITLE_ID UINT64_C(0x0400486024dec000)

enum {
    IZ_ROOM_DEFAULT_MIB = 384,
    IZ_ROOM_MAX_MIB = 3072,
    IZ_ROOM_OVERHEAD_MIB = 168,
    IZ_ROOM_STEP = 8,
    IZ_EXEFS_MIN_MIB = 96,
    IZ_ROOM_AUTO_MIN = IZ_ROOM_OVERHEAD_MIB + IZ_EXEFS_MIN_MIB,
    IZ_EXEFS_AUTO_MAX_MIB = 1024,
    IZ_EXEFS_MAX_MIB = IZ_ROOM_MAX_MIB - IZ_ROOM_OVERHEAD_MIB,
    IZ_REPORTED_MIN_MIB = 2048,
    IZ_REPORTED_MAX_MIB = 12288,
    IZ_REPORTED_STEP_MIB = 128,
    IZ_SPLIT_MAX_MIB = 4000
};

#include "game_layout.h"
#define IZ_SAVE_SUFFIX IZ_GAME_SAVE_SUFFIX

typedef enum {
    IZ_LANGUAGE_SYSTEM,
    IZ_LANGUAGE_JAPANESE,
    IZ_LANGUAGE_ENGLISH_US,
    IZ_LANGUAGE_ENGLISH_UK,
    IZ_LANGUAGE_FRENCH,
    IZ_LANGUAGE_FRENCH_CA,
    IZ_LANGUAGE_GERMAN,
    IZ_LANGUAGE_ITALIAN,
    IZ_LANGUAGE_SPANISH,
    IZ_LANGUAGE_SPANISH_LATAM,
    IZ_LANGUAGE_DUTCH,
    IZ_LANGUAGE_PORTUGUESE,
    IZ_LANGUAGE_PORTUGUESE_BR,
    IZ_LANGUAGE_RUSSIAN,
    IZ_LANGUAGE_KOREAN,
    IZ_LANGUAGE_CHINESE_SIMPLIFIED,
    IZ_LANGUAGE_CHINESE_TRADITIONAL,
    IZ_LANGUAGE_POLISH,
    IZ_LANGUAGE_THAI,
    IZ_LANGUAGE_DEFAULT,
    IZ_LANGUAGE_COUNT
} IzGameLanguage;

typedef struct {
    IzGameLanguage language;
    unsigned save_slot;
    bool auto_clean, progress_screens, overlay_sidebar, remember_overlay;
    bool in_game_menu, show_hud;
    unsigned menu_keys;
    bool layered1, layered2, route_error, iz2s_all, hb_all, hb_configured, gallery, focus, usb_hint;
    char pc_address[22];  // Empty selects LAN discovery.
} IzLibrarySettings;

typedef struct {
    bool enabled;
    unsigned next, good_mask, blocked;
} IzLearnedMemory;

typedef struct {
    IzLearnedMemory learned;
    BrPerformance performance;
    unsigned room, exefs_budget, reported_mib, direct_slot, hud;
    IzGameLanguage language;
    bool native_nvn, dlc_enabled;
    unsigned menu_override, hud_override;
} IzGameSettings;

bool iz_sibling_path(const char *self, const char *leaf, char *, size_t);
/* Logical app data follows the SD installation marker; executable paths stay literal. */
const char *iz_install_root(void);
bool iz_app_data_path(const char *self, const char *leaf, char *, size_t);
bool iz_app_data_prepare(const char *self);

typedef struct IzTitleDataCandidates {
    char paths[6][704];
    size_t count, primary_count;
} IzTitleDataCandidates;

/* In selection order, including absent folders from the current install pair. */
bool iz_title_data_candidates(const char *self, uint64_t title, const char *prefix, const char *suffix,
                              bool layered_compat, IzTitleDataCandidates *out);
bool iz_title_data_path(const char *self, uint64_t title, const char *prefix, const char *suffix,
                        bool layered_compat, char *, size_t);
bool iz_find_import_keys(const char *self, char *, size_t);
bool iz_game_data_path(const char *self, uint64_t title, char *, size_t);
bool iz_game_save_path(const char *self, uint64_t title, char *, size_t);
bool iz_switch1_reserved_slots(const char *self, uint64_t title, unsigned *reserved);
unsigned iz_game_direct_slot(const char *self, uint64_t title);
bool iz_select_direct_slot(const char *self, uint64_t title, unsigned slot);
bool iz_save_child_path(const char *root, const char *parent, const char *name, bool layered, char *, size_t);
unsigned iz_game_room(const char *self, uint64_t title);
bool iz_switch1_data_location(const char *self, uint64_t title, char *, size_t);
bool iz_switch1_layered_location(const char *self, uint64_t title, char *, size_t);
bool iz_switch1_save_source(const char *self, uint64_t title, char *, size_t);
bool iz_switch1_data_path(const char *self, uint64_t title, char *, size_t);
unsigned iz_switch1_room(const char *self, uint64_t title);
bool iz_direct_memory_settings(const char *self, uint64_t title, unsigned *manual, IzLearnedMemory *learned);
bool iz_update_game_learning(const char *self, uint64_t title, const IzLearnedMemory *expected, const IzLearnedMemory *next);
IzLearnedMemory iz_game_learned_memory(const char *self, uint64_t title);
unsigned iz_game_reported_mib(const char *self, uint64_t title);
unsigned iz_step_reported_mib(unsigned current, int delta);
unsigned iz_game_exefs_budget(const char *self, uint64_t title);
unsigned iz_room_for_exefs(unsigned room, unsigned budget);
bool iz_game_dlc(const char *self, uint64_t title);
bool iz_read_nup_launch(const char *self, uint64_t title, bool *enabled, bool *custom);
bool iz_reset_nup_launch(const char *self, uint64_t title);
bool iz_read_game_layered_launch(const char *self, uint64_t title, bool *enabled);
bool iz_set_game_layered_launch(const char *self, uint64_t title, bool enabled);
bool iz_read_game_dlc(const char *self, uint64_t title, bool *enabled);
bool iz_set_game_dlc(const char *self, uint64_t title, bool enabled);
bool iz_save_direct_tuning(const char *,uint64_t,const BrPerformance *,unsigned);
BrPerformance iz_game_performance(const char *self, uint64_t title);
unsigned iz_game_hud(const char *self, uint64_t title);
bool iz_game_native_nvn(const char *self, uint64_t title);
IzGameLanguage iz_game_language(const char *self, uint64_t title);
IzGameLanguage iz_switch1_game_language(const char *self, uint64_t title);
IzGameSettings iz_default_game_settings(uint64_t title, bool switch1);
bool iz_game_settings_snapshot(const char *self, uint64_t title, bool switch1,
                               char *folder, size_t cap, IzGameSettings *out);
IzGameSettings iz_load_game_settings(const char *self, uint64_t title, bool switch1);
bool iz_save_game_settings(const char *self, uint64_t title, bool switch1, const IzGameSettings *);
// Startup visibility and the last selected display mode are independent.
enum { IZ_INHERIT, IZ_FORCE_ON, IZ_FORCE_OFF };
typedef struct { bool menu, panel, sidebar, remember; unsigned mode, keys; } IzOverlayStartup;
static inline bool iz_overlay_enabled(unsigned choice,bool inherited) {
    return choice==IZ_FORCE_ON || (choice!=IZ_FORCE_OFF && inherited);
}
IzOverlayStartup iz_overlay_startup(const char *self, uint64_t title);
bool iz_overlay_sidebar(void);
bool iz_overlay_start(const char *self, uint64_t title, unsigned mode, IzOverlayStartup start);
bool iz_overlay_remember(void);
void iz_overlay_request(unsigned mode, int sidebar);
int iz_overlay_flush(void);
bool iz_layered_progress_screens(void);
IzLibrarySettings iz_load_library_settings(void);
bool iz_save_library_settings(const IzLibrarySettings *);
const char *iz_game_language_label(IzGameLanguage);
uint64_t iz_game_language_code(IzGameLanguage);
int iz_game_application_language(IzGameLanguage);
IzGameLanguage iz_supported_language(IzGameLanguage selected, uint64_t system, uint32_t mask);
unsigned iz_transfer_split(const char *self);
unsigned iz_room_from_args(const char *args);

#endif
