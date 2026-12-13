#include "boot.h"
#include "cover.h"
#include "content_grid.h"
#include "game_card.h"
#include "archive_inventory.h"
#include "diagnostic_log.h"
#include "direct_crash_paths.h"
#include "layered/bridge.h"
#include "layered/launch_observation.h"
#include "layered/launch_recovery.h"
#include "layered/recovery_paths.h"
#include "layered/save_slot.h"
#include "library_cache.h"
#include "nup_parts.h"
#include "save_backup.h"
#include "save_history.h"
#include "storage.h"
#include "storage_verify.h"
#include "storage_cleanup.h"
#include "save_history_menu.h"
#include "sd_parts.h"
#include "settings.h"
#include "switch_archive_internal.h"
#include "switch1/archive_preview.h"
#include "transfer.h"
#include "mod_ftp.h"
#include "mod_archive.h"
#include "usb_prepare.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#ifndef IZ_PREVIEW
#include <arpa/inet.h>
#include <inttypes.h>
#include "shortcut_catalog.h"
#include "layered/split_romfs.h"
#include <stdatomic.h>
#include <sys/socket.h>
#include <unistd.h>
#include <switch.h>
#include "save_history_reader.h"
#include "layered/modfiles_reader.h"
#include "layered/session.h"
#include "external_library_state.h"
#include "usb_import.h"
#include "layered/return_snapshot.h"
#endif
#include "font.h"
#include "ui_labels.h"

enum { WIDTH = 1920, HEIGHT = 1080, GAME_COLUMNS = 4, GAME_ROWS = 2,
       GAME_PAGE = GAME_COLUMNS * GAME_ROWS, FILE_PAGE = 10 };
enum { GRID_X = 88, GRID_Y = 222, GRID_BOTTOM = 938, TILE_WIDTH = 268, TILE_HEIGHT = 480,
       TILE_X_GAP = 17, TILE_Y_GAP = 18, TILE_STRIDE = TILE_HEIGHT + TILE_Y_GAP,
       TILE_ART_Y = 65, TILE_ART_HEIGHT = 242 };
enum { BRAND_X = 64, BRAND_Y = 42, BRAND_SIZE = 70 };
enum {
    BG = 0x0d1421, PANEL = 0x131d30, CARD = 0x1b2940, CONTROL = 0x242e42,
    OUTLINE = 0x34445c, TEXT = 0xf4f7fc, MUTED = 0xb1bed1, TEAL = 0x8ce8d7, ACTIVE_CARD = 0x294357,
    GOLD = 0xffce88, HOST_WARNING_BG = 0x3c302b, ALERT_BG = 0x392435, ALERT_INK = 0xffc5d7,
    DELETE_EDGE = 0xd46375, DELETE_TEXT = 0xff96a5,
    SWITCH1_BG = 0x4a3040, SWITCH1_INK = 0xffb7bd,
    SWITCH2_BG = 0x233b57, SWITCH2_INK = 0xb3dcff, FORMAT_BG = 0x182438
};
enum { BODY_TEXT = 1, TITLE_TEXT = 2, FOOTER_TEXT = 3, DETAIL_TEXT = 4 };
typedef enum { VIEW_LIBRARY, VIEW_FILES, VIEW_SAVES } View;
typedef enum { DIALOG_NONE, DIALOG_ARCHIVES, DIALOG_OPTIONS, DIALOG_TRANSFER, DIALOG_CANCEL_TRANSFER,
               DIALOG_SETTINGS, DIALOG_ROOM, DIALOG_EXEFS, DIALOG_REPORTED_MEMORY, DIALOG_LANGUAGE, DIALOG_CONFIRM_SETTINGS,
               DIALOG_DELETE, DIALOG_DELETE_IMAGE, DIALOG_DELETE_ALL_SAVES, DIALOG_CONFIRM_COMPATIBILITY, DIALOG_LAUNCH_ERROR,
               DIALOG_SAVE_BACKUP, DIALOG_DIAGNOSTICS, DIALOG_GAME_LOG, DIALOG_EXTERNAL_SOURCES, DIALOG_EXTERNAL_GAMES, DIALOG_LAYERED, DIALOG_LAYERED_WAIT,
               DIALOG_SWITCH_SAVES, DIALOG_DIRECT_SLOT, DIALOG_SAVE_HISTORY, DIALOG_STORAGE, DIALOG_SD_PARTS, DIALOG_NUP_PREPARE, DIALOG_NUP_PLAY, DIALOG_SWITCH_CONTENT, DIALOG_NUP_ADDONS, DIALOG_GLOBAL_SETTINGS, DIALOG_GLOBAL_LANGUAGE,
               DIALOG_CONFIRM_GLOBAL, DIALOG_HOST_REQUIRED, DIALOG_RETURN_SNAPSHOT } Dialog;
enum { NUP_INTENT_MANAGE, NUP_INTENT_PLAY, NUP_INTENT_MODS, NUP_INTENT_SETTINGS };
enum { NUP_PLAY_DIRECT, NUP_PLAY_LAYERED, NUP_PLAY_DEFAULT, NUP_PLAY_SETTINGS, NUP_PLAY_PREPARED, NUP_PLAY_COUNT };
enum { GAME_OPTION_LAUNCH, GAME_OPTION_SAVES, GAME_OPTION_MODS, GAME_OPTION_UPDATES, GAME_OPTION_IZ2S, GAME_OPTION_TOOLS,
       GAME_OPTION_STORAGE, GAME_OPTION_SETTINGS, GAME_OPTION_ARCHIVE, GAME_OPTION_SOURCE_FILES, GAME_OPTION_DIAGNOSTICS,
       GAME_OPTION_DIRECT_PROFILE, GAME_OPTION_BACKUP, GAME_OPTION_COMPATIBILITY,
       GAME_OPTION_DELETE_IMAGE, GAME_OPTION_DELETE_ALL_SAVES, GAME_OPTION_COUNT };
enum { GAME_SETTING_LANGUAGE, GAME_SETTING_ROOM, GAME_SETTING_EXEFS, GAME_SETTING_REPORTED, GAME_SETTING_NATIVE_NVN,
       GAME_SETTING_RESET };
enum { GLOBAL_LANGUAGE, GLOBAL_SAVE_SLOT, GLOBAL_AUTO_CLEAN, GLOBAL_PROGRESS, GLOBAL_PATHS, GLOBAL_HOME_MODS, GLOBAL_SETTING_COUNT };
enum { LANGUAGE_COLUMNS = 2, SWITCH_SAVE_FOLDERS = 28, SWITCH_SAVE_PAGE = 8 };
enum { DIAG_IMAGE, DIAG_LAST_GAME, DIAG_GAME_LOG, DIAG_PREVIOUS_GAME_LOG, DIAG_LAYERED_LOG, DIAG_CRASH, DIAG_PREVIOUS_CRASH,
       DIAG_LAUNCH_LOG, DIAG_KAIHEN_STATUS,
       DIAG_RESTORE_LOG, DIAG_RECOVERY, DIAG_PREPARE, DIAG_SUPPORT, DIAG_DONORS, DIAG_TIMING, DIAG_SCAN,
       DIAG_COUNT, DIAG_VISIBLE = 7, DIAG_LOG_ROWS = 18 };

static const char *const diagnostic_labels[DIAG_COUNT] = {
    "Check game files", "Last LayeredFS launch", "Game log", "Previous game log", "LayeredFS log", "Loader crash report",
    "Previous loader crash report", "Launch errors for all games",
    "kaiHEN LayeredFS status", "LayeredFS restore log", "Donor recovery", "LayeredFS preparation and launch",
    "Active host and next-start settings", "Donor selection log", "LayeredFS timing log", "Library scan log"
};
#define IZ_SCAN_LOG "library-scan.log"
#ifndef IZ_PREVIEW
static const char kaihen_status[] = "sdmc:/kaihen/layeredfs/status.txt";
static const char restore_log[] = IZ_LFS_RESTORE_LOG;
#endif

static const char sd_root[] = "sdmc:/";
extern const unsigned char iz_brand[], iz_brand_end[];
extern const unsigned char iz_brand_compact[], iz_brand_compact_end[];

typedef IzLibraryEntry Entry;
typedef struct { Entry game; bool marked; } Duplicate;
typedef struct { char path[512], label[64]; } SwitchSaveFolder;
#ifndef IZ_PREVIEW
// Only the reader writes the discovered folders until done is published.
typedef struct {
    Thread thread;
    atomic_bool done, cancel;
    const char *self;
    uint64_t title;
    bool switch1, resolved, selected;
    unsigned active, present, select_slot;
    size_t count;
    SwitchSaveFolder folders[SWITCH_SAVE_FOLDERS];
} SaveSlotReader;
typedef enum { LAYERED_RESTORE, LAYERED_OPEN, LAYERED_DONORS, LAYERED_PREVIEW, LAYERED_SPACE, LAYERED_ENLARGE, LAYERED_LAUNCH,
               LAYERED_SAVE_SWITCH_SETTINGS, LAYERED_RETURN_CHOICES, LAYERED_RETURN_FILES,
               LAYERED_MOD_SETS, LAYERED_MOD_PROFILES, LAYERED_MOD_INBOX, LAYERED_MOD_INSPECT, LAYERED_MOD_INSTALL,
               LAYERED_MOD_DELETE_REVIEW, LAYERED_MOD_DELETE, LAYERED_MOD_REFRESH,
               LAYERED_HOME_TITLES, LAYERED_HOME_VERSIONS, LAYERED_HOME_PACKS, LAYERED_HOME_REVIEW, LAYERED_HOME_CHANGE,
               LAYERED_PATCH_CATALOG, LAYERED_PATCH_CHANGE, LAYERED_BUILD_IMAGE, LAYERED_PATCH_SOURCE,
               LAYERED_RETURN_SNAPSHOT, LAYERED_IMPORT_SAVE, LAYERED_HISTORY_SAVE, LAYERED_HISTORY_TARGETS,
               LAYERED_ATMOSPHERE_READ, LAYERED_ATMOSPHERE_CHANGE, LAYERED_MOD_PREPARE, LAYERED_UPDATE_READ, LAYERED_UPDATE_CHANGE, LAYERED_EXTERNAL_CHECK, LAYERED_DIRECT_BACKUP, LAYERED_DELETE_DUPLICATES } LayeredAction;
typedef struct {
    Thread thread;
    UEvent wake;
    atomic_bool ready, stopping;
    bool started, unavailable, busy, warm, library, disk_ready;
    uint64_t epoch, requested_epoch;
    // Only the source reader accesses this bounded retry history.
    struct { uint64_t key, epoch, until; bool visible; } misses[64];
    size_t next_miss;
    Entry entry;
    char source[512], keys[512], cache[512];
    Cover image;
} CoverWorker;

// Read up to one page per wake. A moving viewport can span a third row.
typedef struct {
    Thread thread;
    UEvent wake;
    atomic_bool done, cancel, stopping;
    atomic_uint completed;
    bool started, unavailable, busy, reclaim;
    uint64_t epoch, miss_epoch, missed[(GAME_ROWS + 1) * GAME_COLUMNS + 1];
    size_t selected, first, end, next_miss;
    unsigned count, taken;
    char dir[512];
    struct {
        size_t index;
        uint64_t key;
        Cover image;
    } batch[GAME_COLUMNS * GAME_ROWS];
} CachedCovers;

typedef struct {
    Thread thread;
    UEvent wake;
    atomic_bool done, stop, stopping;
    bool started, unavailable, wanted, active, host_usable, reading_dates;
    uint64_t generation, request_generation, host_id, selected_at;
    IzRecentCard *recent;
    unsigned recent_count, next_recent;
    const char *self;
    Entry key, request;
    IzGameCardDetails result;
    IzCardTimes times;
    IzShortcutDetail detail;
    bool exporting, reuse_details, exported;
} CardWorker;

typedef struct {
    Thread thread;
    atomic_bool finished, stop_preparing;
    atomic_int user_state;
    uint64_t launch_uid[2];
    uint32_t user_result;
    const char *self;
    LayeredAction action;
    Dialog previous;
    uint64_t started, ended;
    unsigned seconds;
    Mutex progress_lock;
    unsigned operations, visible_operations;
    bool progress_changed, compact_progress;
    char last_line[512], visible_line[512];
    int result;
    bool active, settings_only, back_requested, restore_sleep, pc_owner, check_before_resize;
    unsigned settings_section;
    IzLibraryFocus launch_focus;
    uint64_t focus_revision;
    Entry entry;
    char path[512];
} LayeredWork;
enum { LFS_USER_IDLE, LFS_USER_REQUESTED, LFS_USER_OPEN, LFS_USER_DONE, LFS_USER_CLOSED };

static bool layered_work_opens_mod_list(LayeredAction action) {
    return action == LAYERED_MOD_SETS || action == LAYERED_MOD_PROFILES || action == LAYERED_MOD_INBOX ||
           action == LAYERED_ATMOSPHERE_READ || action == LAYERED_MOD_PREPARE || action == LAYERED_MOD_REFRESH;
}

static bool layered_work_can_go_back(LayeredAction action) {
    return action == LAYERED_OPEN || action == LAYERED_DONORS || action == LAYERED_PREVIEW ||
           action == LAYERED_UPDATE_READ || action == LAYERED_SPACE || action == LAYERED_PATCH_SOURCE || action == LAYERED_ENLARGE ||
           layered_work_opens_mod_list(action);
}
#endif
typedef struct {
    Entry entry;
    uint64_t cover_revision;
    bool active, blocked, russian, valid;
} TileKey;
// The renderer stores at most one page of fully painted tiles. Rounded
// corners remain transparent to the screen-position-dependent panel behind them.
typedef struct {
    TileKey keys[GAME_PAGE];
    uint32_t samples[GAME_PAGE][TILE_HEIGHT][TILE_WIDTH];
} TileCache;

typedef struct {
    char name[512];
    uint64_t key;
    uint64_t revision, retry_at;
    Cover image;
    bool used;
} CoverSlot;

typedef struct {
    IzGameCardDetails card_details;
    bool card_ready;
    Entry *items;
    size_t count, capacity, selected, first, next_cover, scan_count, cover_warm;
    size_t library_first, library_column;
    double scroll, scroll_from, scroll_to;
    uint64_t scroll_started;
    uint64_t cache_generation;
    bool library_cache_filtered, library_scan_complete, shortcuts_refresh_pending;
    char shortcut_status[112];
    bool iz2s_menu, shortcut_published;
    IzLibraryFocus launch_focus;
    char cache_dir[512], switch_keys[512];
    const char *self;
    char switch_update_name[512], switch_update_source[512], switch_update_error[192];
    uint64_t switch_update_bytes;
    uint32_t switch_update_version;
    char switch_update_display_version[17];
    bool switch_update_imported, switch_update_embedded, switch_update_enabled, switch_update_toggle;
    CoverSlot covers[GAME_PAGE * 2];
    TileCache *tiles;
    bool tried_tiles;
    Cover brand;
    char path[512], notice[200];
    char save_root[512], save_path[512], return_game[512], save_title[128];
    SwitchSaveFolder switch_saves[SWITCH_SAVE_FOLDERS];
    size_t switch_save_count, switch_save_cursor;
    bool switch_saves_loading;
    unsigned direct_slot, direct_present, direct_cursor, direct_select;
    char switch_save_focus[512];
#ifndef IZ_PREVIEW
    SaveSlotReader *slot_reader;
#endif
    IzSaveHistory history;
    IzSaveProfiles history_profiles;
    IzSaveHistoryRoute history_route;
    unsigned history_slot, history_active;
    size_t history_cursor, history_profile;
    bool history_details, history_loading, history_menu;
    bool history_list_loading, history_list_failed;
    unsigned history_shift;
#ifndef IZ_PREVIEW
    HistoryReader history_reader;
    ModFilesReader mod_files;
#endif
    HistoryAction history_job;
    size_t history_action;
    unsigned history_target, history_available, history_confirmable;
    unsigned history_keep;
    bool history_policy;
    char history_message[180];
    IzStorageReport storage;
    bool storage_scan;
    char storage_source[512], storage_import[512], storage_target[256];
    bool storage_verifying, storage_confirm, storage_pending;
    enum { STORAGE_VERIFY, STORAGE_CLEAN, STORAGE_UNDO } storage_action;
    uint64_t storage_shown;
    IzKitCheck storage_check;
    bool parts_join, parts_running, parts_finished, parts_pending_exists, parts_allow_large;
    unsigned parts_size_index, parts_name_index;
    uint64_t parts_shown, parts_total;
    char parts_source[512], parts_target[512];
    IzSdPartsResult parts_result;
    char nup_source[512], nup_target[256], nup_checked_target[256], nup_retained[512], nup_message[640];
    uint64_t nup_needed, nup_free, nup_shown;
    IzNupOrphan nup_orphan;
    IzLayeredMetadata nup_metadata;
    Entry nup_entry;
    Dialog nup_parent;
    unsigned nup_intent, nup_play_cursor;
    bool nup_layered_default, nup_play_error, nup_after_prepare, nup_host_unavailable, nup_check_retry;
    IzLayeredProgress nup_progress;
    bool nup_free_known, nup_ready, nup_running, nup_finished, nup_success, nup_existing, nup_unready, nup_retirable;
    bool nup_checking, nup_starting, nup_retiring, nup_retired, nup_back_requested, nup_cancel_requested;
    bool nup_verifying, nup_verify_failed, nup_rebuildable, nup_rebuilding, nup_rebuild_confirm;
#ifndef IZ_PREVIEW
    Thread storage_thread;
    atomic_bool storage_cancel, storage_done;
    atomic_uint_fast64_t storage_progress;
    Thread parts_thread;
    atomic_bool parts_stop, parts_done;
    atomic_uint_fast64_t parts_progress;
    Thread nup_thread;
    atomic_bool nup_done, nup_stop;
#endif
    bool switch_saves_active;
    View save_return_view;
    bool show_all, scanning, restore_game;
    View view;
    Dialog dialog, host_dialog_return;
    uint64_t host_program_id;
    IzHostPlatform host_platform;
    char host_dialog_title[128];
    Entry options_game;
    bool options_from_layered, game_options_tools, layered_recovery_tools;
    size_t *archive_indices, archive_count, archive_cursor;
    IzArchiveExcluded *archive_excluded;
    size_t archive_excluded_count;
    bool archive_return, content_catalog;
    unsigned game_option;
    char address[sizeof("http://255.255.255.255:65535")], code[IZ_TRANSFER_CODE_DIGITS + 1];
    IzTransferStatus transfer_status;
    uint64_t received, total;
    char transfer_name[IZ_TRANSFER_NAME_CAP], cancel_transfer_name[IZ_TRANSFER_NAME_CAP];
    bool mod_transfer_requested, mod_usb_requested, transfer_mods;
    char transfer_game[128];
    char transfer_install_message[256];
    char transfer_directory[512];
    uint64_t transfer_speed, transfer_eta, transfer_redraw_ms;
    IzTransferQueue transfer_queue;
    unsigned transfer_queue_revision, transfer_queue_page;
    unsigned transfer_pending, transfer_completed, transfer_job, cancel_transfer_job;
    IzTransferTotals transfer_visit_start, transfer_visit;
    bool transfer_refresh;
    unsigned game_setting, requested_room;
    IzGameSettings settings, original_settings;
    IzLibrarySettings global_settings, original_global_settings;
    unsigned global_setting;
    bool session_paths, draft_paths, known_paths_file, paths_host_unavailable;
#ifndef IZ_PREVIEW
    IzPathHost draft_paths_host;
#endif
    Dialog settings_return, content_return;
    uint64_t game_settings_title;
    bool settings_discard, settings_error, settings_exit, exit_requested;
    bool nup_dlc_unreadable;
    bool profile_picker_returned, shortcut_launch;
    bool direct_launch_retry, direct_retry_has_profile, direct_error_log;
    bool quick_layered;
    uint64_t direct_retry_profile[2];
    Dialog profile_launch_return;
    const char *profile_status;
    IzLaunchError launch_error;
    bool backup_queued;
    IzSaveBackupResult backup_result;
    char backup_label[IZ_SAVE_BACKUP_LABEL_SIZE];
    unsigned diagnostic;
    const char *diagnostic_status;
    bool diagnostic_ok, recovery_retry, log_profile_retry;
    char diagnostic_host[104], diagnostic_memory[128], diagnostic_nup[512];
    IzDiagnosticLog log;
    char log_path[512], log_export_folder[512], log_export_name[IZ_LOG_EXPORT_NAME_CAP];
    size_t log_first, log_column;
#ifndef IZ_PREVIEW
    IzReturnSnapshot return_snapshot;
    Dialog return_snapshot_parent;
    bool return_snapshot_finished, return_snapshot_automatic;
    char return_snapshot_name[192], return_snapshot_message[512];
    ExternalLibrary external;
    CardWorker card;
    IzShortcuts *detail_list;
    uint64_t details_due;
    CoverWorker cover_worker;
    CachedCovers cached_covers;
    IzLayeredSession layered;
    Entry layered_entry;
    struct {
        IzLayeredPage page, history[IZ_LAYERED_HISTORY];
        IzLayeredSettings saved;
        LfsPreview preview;
        char slot[sizeof(((IzLayeredSession *)0)->slot)];
        char donor_issue[sizeof(((IzLayeredSession *)0)->donor_issue)];
        unsigned history_count;
        bool active, settings_only, keep_prepared, saved_changes, refresh_donors;
        bool preview_ready, bits_ok, services_ok, save_folder_unavailable;
    } layered_options;
    LayeredWork layered_work;
    Dialog layered_parent;
    bool layered_exit;
    Duplicate *duplicates;
    size_t duplicate_count, duplicate_cursor, duplicate_marked;
#endif
} Browser;

#ifndef IZ_PREVIEW
static void draw_external_library(const Browser *b);
#endif

static size_t page_size(const Browser *b) {
    return b->view == VIEW_LIBRARY ? GAME_PAGE : FILE_PAGE;
}

static size_t game_rows(size_t count) {
    return count / GAME_COLUMNS + (count % GAME_COLUMNS != 0);
}

static const char *view_path(const Browser *b) {
    if (b->view == VIEW_SAVES) return b->save_path;
    return b->view == VIEW_FILES ? b->path : sd_root;
}

static bool library_game(const Browser *b) {
    return b->view == VIEW_LIBRARY && b->count;
}

static bool game_is_switch2(const Entry *entry) {
    return entry->nup || entry->switch2_edition || (entry->title_id >> 56) == 4;
}

static bool host_blocks_game(const Browser *b, const Entry *entry) {
    return b->host_platform == IZ_HOST_SWITCH1 && !entry->directory && game_is_switch2(entry);
}

static bool game_option_available(const Entry *game, unsigned option) {
    const bool known = game->title_id != 0;
    const bool layered = !game->nup && (game->switch1 || game->loose || game->archive || game->layered_only);
    switch (option) {
        case GAME_OPTION_SAVES: case GAME_OPTION_STORAGE: case GAME_OPTION_DELETE_ALL_SAVES:
            return known;
        case GAME_OPTION_LAUNCH: return !game->incomplete && (layered || (known && game->nup));
        case GAME_OPTION_MODS: return known && (layered || game->nup) && !game->incomplete;
        case GAME_OPTION_UPDATES: return known && !game->incomplete && (game->switch1 || (game->nup && game->nup_addons == NUP_ADDONS_PRESENT));
        case GAME_OPTION_IZ2S:
            return known && !game->directory && !game->incomplete && !game->needs_exefs &&
                (game->switch1 || game->nup || game->archive || game->loose);
        case GAME_OPTION_SETTINGS: return known;
        case GAME_OPTION_BACKUP: return known && !game->switch1;
        case GAME_OPTION_DIAGNOSTICS:
            return game->switch1 || game->archive || game->incomplete ||
                (game->layered_only ? known : game->loose || game->nup);
        case GAME_OPTION_DIRECT_PROFILE:
            return known && !game->directory && !game->switch1 && !game->incomplete && !game->needs_exefs &&
                !game->layered_only && game_is_switch2(game) && (game->nup || game->loose);
        case GAME_OPTION_COMPATIBILITY: return game->switch1 && !game->incomplete;
        case GAME_OPTION_SOURCE_FILES: return known;
        case GAME_OPTION_ARCHIVE:
            return (game->switch1 || game->archive) && !game->directory && !game->incomplete &&
                iz_archive_kind(game->name, NULL) != IZ_ARCHIVE_NONE;
        case GAME_OPTION_DELETE_IMAGE: return game->nup || game->loose || game->archive || game->switch1;
        case GAME_OPTION_TOOLS:
            for (unsigned tool = GAME_OPTION_STORAGE; tool < GAME_OPTION_COUNT; ++tool)
                if (game_option_available(game, tool)) return true;
            return false;
        default: return false;
    }
}

static bool game_option_on_page(const Entry *game, bool tools, unsigned option) {
    return (option >= GAME_OPTION_STORAGE) == tools && game_option_available(game, option);
}

static bool game_option_visible(const Browser *b, unsigned option) {
    if (option == GAME_OPTION_IZ2S && (!b->iz2s_menu || b->view != VIEW_LIBRARY || b->archive_return || b->options_from_layered)) return false;
    return game_option_on_page(&b->options_game, b->game_options_tools, option);
}

static bool can_try_layered(const Browser *b) {
    const Entry *game = &b->options_game;
    return b->view == VIEW_LIBRARY && !b->archive_return && !b->options_from_layered &&
        !game->switch1 && !game->archive && (game->title_id >> 56) == 4 &&
        game_option_visible(b, GAME_OPTION_LAUNCH) && game_option_available(game, GAME_OPTION_DIRECT_PROFILE);
}

static bool diagnostic_available(const Entry *game, unsigned row) {
    if (!game->name[0]) return row >= DIAG_LAUNCH_LOG;
    if (row == DIAG_PREVIOUS_CRASH || row == DIAG_PREVIOUS_GAME_LOG)
        return game_option_available(game, GAME_OPTION_DIRECT_PROFILE);
    return true;
}

#ifndef IZ_PREVIEW
static void show_game_options_page(Browser *b, bool tools, unsigned selected) {
    b->game_options_tools = tools;
    b->game_option = selected;
    while (b->game_option < GAME_OPTION_COUNT &&
           !game_option_visible(b, b->game_option)) ++b->game_option;
}

static void open_game_options(Browser *b, const Entry *game, bool from_layered) {
    b->options_game = *game;
    b->options_from_layered = from_layered;
    b->shortcut_published = false;
    b->shortcut_status[0] = 0;
    b->archive_return = false;
    b->profile_status = NULL;
    show_game_options_page(b, false, GAME_OPTION_LAUNCH);
    b->dialog = DIALOG_OPTIONS;
}

static bool open_game_content(Browser *b) {
    if (b->selected >= b->count) return false;
    const Entry *game = &b->items[b->selected];
    if (!game_option_available(game, GAME_OPTION_MODS) && !game_option_available(game, GAME_OPTION_UPDATES)) return false;
    open_game_options(b, game, false);
    show_game_options_page(b, false, GAME_OPTION_MODS);
    return true;
}

static bool layered_error_can_play_direct(const Browser *b) {
    return b->layered_parent == DIALOG_NUP_PREPARE && b->nup_intent == NUP_INTENT_PLAY &&
        b->nup_source[0] && b->layered.id == b->nup_entry.title_id && !strcmp(b->layered.path, b->nup_target) &&
        (b->layered.screen == IZ_LFS_GAME_ERROR || b->layered.screen == IZ_LFS_DONOR_ERROR);
}

static bool layered_donor_confirmation(IzLayeredScreen screen) {
    return screen == IZ_LFS_CONFIRM_SAVE || screen == IZ_LFS_CONFIRM_BITS || screen == IZ_LFS_CONFIRM_SERVICES || screen == IZ_LFS_CONFIRM_ROUTE;
}
#endif

#ifndef IZ_PREVIEW
static void open_archives(Browser *b) {
    free(b->archive_indices);
    const size_t total = b->count + (b->view == VIEW_LIBRARY ? b->archive_excluded_count : 0);
    b->archive_indices = total ? malloc(total * sizeof(*b->archive_indices)) : NULL;
    b->archive_count = 0;
    if (b->archive_indices && b->content_catalog) {
        b->archive_count = iz_content_inventory_collect(b->items, b->count, b->archive_indices, total);
    } else if (b->archive_indices && b->view == VIEW_FILES) {
        for (size_t i = 0; i < b->count; ++i)
            if (b->items[i].nup || b->items[i].archive || b->items[i].switch1)
                b->archive_indices[b->archive_count++] = i;
    } else if (b->archive_indices)
        b->archive_count = iz_archive_inventory_collect(b->items, b->count, b->archive_indices, total);
    if (b->archive_indices && !b->content_catalog && b->view == VIEW_LIBRARY)
        for (size_t i = 0; i < b->archive_excluded_count; ++i)
            b->archive_indices[b->archive_count++] = b->count + i;
    b->archive_cursor = 0;
    for (size_t i = 0; i < b->archive_count; ++i)
        if (b->archive_indices[i] == b->selected) { b->archive_cursor = i; break; }
    b->archive_return = false;
    b->dialog = DIALOG_ARCHIVES;
}
#endif

static const Entry *archive_entry(const Browser *b, size_t position, const IzArchiveExcluded **excluded) {
    const size_t index = b->archive_indices[position];
    if (index < b->count) { *excluded = NULL; return &b->items[index]; }
    *excluded = &b->archive_excluded[index - b->count];
    return &(*excluded)->entry;
}

static bool settings_dirty(const Browser *b) {
    const IzGameSettings *now = &b->settings, *before = &b->original_settings;
    return now->learned.enabled != before->learned.enabled || now->learned.next != before->learned.next ||
           now->learned.good_mask != before->learned.good_mask || now->learned.blocked != before->learned.blocked ||
           now->reported_mib != before->reported_mib || now->room != before->room || now->exefs_budget != before->exefs_budget ||
           now->language != before->language || now->native_nvn != before->native_nvn ||
           now->dlc_enabled != before->dlc_enabled || now->direct_slot != before->direct_slot;
}

static bool global_disk_settings_dirty(const Browser *b) {
    const IzLibrarySettings *now = &b->global_settings, *saved = &b->original_global_settings;
    return now->language != saved->language || now->auto_clean != saved->auto_clean ||
           now->save_slot != saved->save_slot || now->progress_screens != saved->progress_screens;
}

static bool global_settings_dirty(const Browser *b) {
    return global_disk_settings_dirty(b) || b->draft_paths != b->session_paths;
}

static bool review_global_settings(const Browser *b) {
    return b->draft_paths != b->session_paths ||
           b->global_settings.auto_clean != b->original_global_settings.auto_clean;
}

static unsigned min_room_for_settings(const Browser *b) {
    return iz_room_for_exefs(IZ_ROOM_DEFAULT_MIB, b->settings.exefs_budget);
}

static const char *display_name(const Entry *entry) {
    if (entry->title[0]) return entry->title;
    if (entry->loose && !entry->name[0]) return "SD card";
    const char *slash = strrchr(entry->name, '/');
    return slash ? slash + 1 : entry->name;
}

#ifndef IZ_PREVIEW
static void show_switch2_host_required(Browser *b, const char *title) {
    snprintf(b->host_dialog_title, sizeof(b->host_dialog_title), "%s", title);
    b->host_dialog_return = b->dialog;
    b->dialog = DIALOG_HOST_REQUIRED;
}
#endif

static uint32_t *pixels;
static int pixel_width = WIDTH;
static int clip_top, clip_bottom = HEIGHT;
static uint32_t rgba(unsigned rgb) {
    return 0xff000000u | (rgb & 0xffu) << 16 | (rgb & 0xff00u) | (rgb >> 16);
}

static void rect(int x, int y, int w, int h, unsigned color) {
    if (x < 0 || w < 1 || h < 1 || x + w > pixel_width) return;
    const uint32_t c = rgba(color);
    for (int iy = y > clip_top ? y : clip_top; iy < y + h && iy < clip_bottom; ++iy) {
        uint32_t *line = pixels + iy * pixel_width + x;
        // The clipped span may start at any pixel. Copy four equal pixels at
        // a time without requiring vector-aligned framebuffer addresses.
        const uint32_t four[4] = {c, c, c, c};
        const int bulk = w & ~3;
        for (int ix = 0; ix < bulk; ix += 4) memcpy(line + ix, four, sizeof four);
        for (int ix = bulk; ix < w; ++ix) line[ix] = c;
    }
}

static void card(int x, int y, int w, int h, unsigned color) {
    const int inset[] = {9, 6, 4, 3, 2, 1, 1, 0};
    for (int d = 0; d < 8; ++d) {
        rect(x + inset[d], y + d, w - 2 * inset[d], 1, color);
        rect(x + inset[d], y + h - 1 - d, w - 2 * inset[d], 1, color);
    }
    rect(x, y + 8, w, h - 16, color);
}

static unsigned next_utf8(const char **text) {
    const unsigned char *p = (const unsigned char *)*text;
    const unsigned lead = *p++;
    if (lead < 0x80) {
        *text = (const char *)p;
        return lead >= 32 && lead != 127 ? lead : 0xfffd;
    }
    const unsigned count = lead >= 0xc2 && lead <= 0xdf ? 1 :
        lead >= 0xe0 && lead <= 0xef ? 2 : lead >= 0xf0 && lead <= 0xf4 ? 3 : 0;
    unsigned code = lead & (count == 1 ? 31u : count == 2 ? 15u : 7u);
    for (unsigned i = 0; i < count; ++i) {
        if ((*p & 0xc0) != 0x80) {
            *text = (const char *)p;
            return 0xfffd;
        }
        code = code << 6 | (*p++ & 63);
    }
    *text = (const char *)p;
    const unsigned minimum[] = {0, 0x80, 0x800, 0x10000};
    return count && code >= minimum[count] && code <= 0x10ffff &&
        !(code >= 0xd800 && code <= 0xdfff) ? code : 0xfffd;
}

static unsigned font_u32(const unsigned char *p) {
    return (unsigned)p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24;
}

static const unsigned char *font_find(unsigned code, int scale) {
    const bool large = scale == TITLE_TEXT, footer = scale == FOOTER_TEXT, detail = scale == DETAIL_TEXT;
    const unsigned char *table = iz_font + (detail ? FONT_DETAIL_OFFSET : footer ? FONT_FOOTER_OFFSET : large ? FONT_BIG_OFFSET : 0);
    size_t lo = 0, hi = detail ? FONT_DETAIL_COUNT : footer ? FONT_FOOTER_COUNT : large ? FONT_BIG_COUNT : FONT_SMALL_COUNT;
    const size_t count = hi;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const unsigned point = font_u32(table + mid * FONT_RECORD);
        if (point < code) lo = mid + 1;
        else hi = mid;
    }
    if (lo < count && font_u32(table + lo * FONT_RECORD) == code)
        return table + lo * FONT_RECORD;
    return code == '?' ? NULL : font_find('?', scale);
}

static int text_width(const char *label, int scale) {
    int width = 0;
    while (*label) {
        const unsigned char *entry = font_find(next_utf8(&label), scale);
        if (entry) width += entry[12];
    }
    return width;
}

static void glyph(int x, int y, const unsigned char *entry, unsigned ink, int scale, int right) {
    if (!entry) return;
    x += (int8_t)entry[8];
    y += (scale == TITLE_TEXT ? 44 : scale == DETAIL_TEXT ? 20 : 23) + (int8_t)entry[9];
    const unsigned char *alpha = iz_font + font_u32(entry + 4);
    const unsigned red = (ink >> 16) & 255, green = (ink >> 8) & 255, blue = ink & 255;
    for (int j = 0; j < entry[11]; ++j) {
        if (y + j < clip_top || y + j >= clip_bottom) continue;
        uint32_t *row = pixels + (y + j) * pixel_width;
        for (int i = 0; i < entry[10]; ++i) {
            const unsigned point = j * entry[10] + i;
            const unsigned opacity = ((alpha[point / 2] >> (4 * (point & 1))) & 15u) * 17u;
            if (!opacity || x + i < 0 || x + i >= pixel_width || x + i >= right) continue;
            const uint32_t bg = row[x + i];
            const unsigned r = (red * opacity + (bg & 255) * (255 - opacity)) / 255;
            const unsigned g = (green * opacity + ((bg >> 8) & 255) * (255 - opacity)) / 255;
            const unsigned b = (blue * opacity + ((bg >> 16) & 255) * (255 - opacity)) / 255;
            row[x + i] = 0xff000000u | b << 16 | g << 8 | r;
        }
    }
}

static void text(int x, int y, const char *label, unsigned ink, unsigned background,
                 int scale, int width) {
    (void)background;
    const bool truncate = text_width(label, scale) > width;
    const int right = x + width;
    const unsigned char *ellipsis = truncate ? font_find(0x2026, scale) : NULL;
    const int last = right - (ellipsis ? ellipsis[12] : 0);
    while (*label) {
        const unsigned char *entry = font_find(next_utf8(&label), scale);
        if (!entry) continue;
        if (x + entry[12] > last) break;
        glyph(x, y, entry, ink, scale, right);
        x += entry[12];
    }
    if (ellipsis) glyph(x, y, ellipsis, ink, scale, right);
}

static void folder(int x, int y, unsigned color) {
    rect(x + 3, y + 1, 15, 5, color);
    card(x, y + 5, 38, 25, color);
}

static void package_icon(int x, int y, unsigned color, unsigned background) {
    card(x, y, 34, 36, color);
    rect(x + 7, y + 7, 20, 3, background);
    rect(x + 7, y + 15, 16, 3, background);
    rect(x + 7, y + 23, 12, 3, background);
}

static bool has_extension(const char *name, const char *extension) {
    const char *dot = strrchr(name, '.');
    return dot && !strcasecmp(dot, extension);
}

#ifndef IZ_PREVIEW
static bool has_nup_name(const char *name, bool first_part) {
    if (has_extension(name, ".nup")) return true;
    const char *suffix = strrchr(name, '.');
    return first_part && suffix && suffix - name >= 4 && !strncasecmp(suffix - 4, ".nup", 4);
}
#endif

static void bytes_label(char *buffer, size_t length, uint64_t bytes) {
    const char *units[] = {"B", "KiB", "MiB", "GiB"};
    double value = (double)bytes;
    unsigned unit = 0;
    while (value >= 1024 && unit < 3) { value /= 1024; ++unit; }
    if (unit) snprintf(buffer, length, "%.1f %s", value, units[unit]);
    else snprintf(buffer, length, "%llu B", (unsigned long long)bytes);
}

static const CoverSlot *find_cover(const Browser *b, const Entry *entry) {
    const CoverSlot *missing = NULL;
    for (size_t i = 0; i < sizeof b->covers / sizeof *b->covers; ++i) {
        const CoverSlot *slot = &b->covers[i];
        if (!slot->used || slot->key != entry->art_key || strcmp(slot->name, entry->name)) continue;
        if (slot->image.pixels) return slot;
#ifndef IZ_PREVIEW
        if (slot->retry_at && armTicksToNs(armGetSystemTick()) >= slot->retry_at) continue;
#endif
        missing = slot;
    }
    return missing;
}

static void clear_covers(Browser *b) {
#ifndef IZ_PREVIEW
    ++b->cover_worker.epoch;
#endif
    for (size_t i = 0; i < sizeof(b->covers) / sizeof(*b->covers); ++i) {
        cover_clear(&b->covers[i].image);
        b->covers[i].used = false;
    }
}

static void cover_pixels(int x, int y, int width, int height, const Cover *image) {
    const int start = y < clip_top ? clip_top - y : 0;
    if (start >= height || y >= clip_bottom) return;
    int source_x[WIDTH];
    for (int i = 0; i < width; ++i) source_x[i] = (i * image->width / width) * 4;
    for (int j = start; j < height && y + j < clip_bottom; ++j) {
        const unsigned char *src = image->pixels + (j * image->height / height) * image->width * 4;
        uint32_t *dest = pixels + (y + j) * pixel_width + x;
        for (int i = 0; i < width; ++i) {
            const unsigned char *p = src + source_x[i];
            if (p[3] == 255)
                dest[i] = 0xff000000u | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
            else if (p[3]) {
                const uint32_t bg = dest[i];
                const unsigned r = (p[0] * p[3] + (bg & 255) * (255 - p[3])) / 255;
                const unsigned g = (p[1] * p[3] + ((bg >> 8) & 255) * (255 - p[3])) / 255;
                const unsigned b = (p[2] * p[3] + ((bg >> 16) & 255) * (255 - p[3])) / 255;
                dest[i] = 0xff000000u | b << 16 | g << 8 | r;
            }
        }
    }
}

static unsigned blend_color(unsigned a, unsigned b, unsigned amount) {
    unsigned color = 0;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        const unsigned channel = (((a >> shift) & 255) * (255 - amount) +
                                  ((b >> shift) & 255) * amount) / 255;
        color |= channel << shift;
    }
    return color;
}

static int round_inset(int row, int height, int radius) {
    const int edge = row < height / 2 ? row : height - row - 1;
    if (edge >= radius) return 0;
    const int distance = radius - edge - 1;
    return radius - (int)sqrt((double)(radius * radius - distance * distance));
}

static void rounded_panel(int x, int y, int width, int height, int radius, unsigned top, unsigned bottom) {
    for (int row = 0; row < height; ++row) {
        const int inset = round_inset(row, height, radius);
        rect(x + inset, y + row, width - 2 * inset, 1, blend_color(top, bottom, row * 255u / (height - 1)));
    }
}

static void read_brand(Browser *b, bool compact) {
    const unsigned char *start = compact ? iz_brand_compact : iz_brand;
    const unsigned char *end = compact ? iz_brand_compact_end : iz_brand_end;
    cover_decode(&b->brand, start, (uintptr_t)end - (uintptr_t)start);
}

static void artwork(const Browser *b, const Entry *e, int x, int y, int width, int height) {
    const CoverSlot *slot = e ? find_cover(b, e) : NULL;
    const Cover *cover = slot ? &slot->image : NULL;
    rounded_panel(x, y, width, height, 16, 0x101928, 0x0c1322);
    const unsigned ink = e && (e->directory || e->needs_exefs) ? GOLD : TEAL;
    if (cover && cover->pixels) {
        int w = width - 16, h = height - 16;
        if ((int64_t)w * cover->height > (int64_t)h * cover->width)
            w = h * cover->width / cover->height;
        else h = w * cover->height / cover->width;
        if (w > 0 && h > 0) cover_pixels(x + (width - w) / 2, y + (height - h) / 2, w, h, cover);
    } else {
        const int inner = height > 230 ? 124 : 94;
        const int cx = x + width / 2, cy = y + height / 2;
        card(cx - inner / 2, cy - inner / 2, inner, inner, PANEL);
        card(cx - inner / 2 + 7, cy - inner / 2 + 7, inner - 14, inner - 14, CARD);
        if (e && e->directory) folder(cx - 19, cy - 15, ink);
        else package_icon(cx - 17, cy - 18, ink, CARD);
    }
}

static void wrapped_title(int x, int y, const char *label, int scale, int width) {
    char first[512];
    const char *cursor = label, *end = label, *space = NULL;
    int used = 0;
    while (*cursor && cursor - label < (ptrdiff_t)sizeof(first) - 5) {
        const char *start = cursor;
        const unsigned point = next_utf8(&cursor);
        const unsigned char *letter = font_find(point, scale);
        if (letter) used += letter[12];
        if (used > width) break;
        end = cursor;
        if (point == ' ') space = start;
    }
    if (!*end || end == label) {
        text(x, y, label, TEXT, PANEL, scale, width);
        return;
    }
    if (space && space != label) end = space;
    const size_t size = (size_t)(end - label);
    memcpy(first, label, size);
    first[size] = 0;
    text(x, y, first, TEXT, PANEL, scale, width);
    while (*end == ' ') ++end;
    text(x, y + (scale == TITLE_TEXT ? 50 : 28), end, TEXT, PANEL, scale, width);
}

static int keycap_width(const char *key) {
    const int width = text_width(key, BODY_TEXT) + 20;
    return width > 36 ? width : 36;
}

typedef struct { char key[24], label[256]; bool right; } FooterShortcut;
static FooterShortcut footer_shortcuts[20];
static unsigned footer_count;

static const char *shortcut_key(const char *key) {
    return !strcmp(key, "L Stick") ? "L3" : !strcmp(key, "R Stick") ? "R3" : key;
}

static int shortcut_width(const char *key, const char *label) {
    return keycap_width(shortcut_key(key)) + 10 + text_width(ui_label(label), FOOTER_TEXT);
}

static bool quick_layered_game(const Browser *b, const Entry *game) {
    return b->quick_layered && !b->recovery_retry && b->view == VIEW_LIBRARY &&
        !game->archive && (game->title_id >> 56) == 4 &&
        game_option_available(game, GAME_OPTION_DIRECT_PROFILE);
}

static bool can_retry_layered(const Browser *b) {
#ifdef IZ_PREVIEW
    return b->quick_layered;
#else
    const IzLaunchError *e = &b->launch_error;
    if (!b->quick_layered || b->recovery_retry || b->view != VIEW_LIBRARY ||
        b->options_from_layered || b->layered_options.active || !e->stage ||
        (e->title >> 56) != 4 || strncmp(e->path, "sdmc:/", 6) ||
        !iz_library_game_path(e->path + 6)) return false;
    return (!strcmp(e->stage, "Launch request") && e->result) ||
           (!strcmp(e->stage, "ExeFS") && e->exefs.check) ||
           !strcmp(e->stage, "Loader settings") || !strcmp(e->stage, "Game runtime");
#endif
}

static int shortcut(int x, const char *key, const char *label) {
    if (footer_count < sizeof footer_shortcuts / sizeof *footer_shortcuts) {
        FooterShortcut *item = &footer_shortcuts[footer_count++];
        snprintf(item->key, sizeof item->key, "%s", shortcut_key(key));
        snprintf(item->label, sizeof item->label, "%s", ui_label(label));
        item->right = !strcmp(key, "+") || !strcmp(key, "−");
    }
    return x + shortcut_width(key, label) + 37;
}

static void collect_footer(const Browser *b) {
#ifndef IZ_PREVIEW
    if (b->dialog == DIALOG_LAYERED_WAIT) {
        if (b->layered_work.action == LAYERED_BUILD_IMAGE || b->layered_work.action == LAYERED_EXTERNAL_CHECK ||
            b->layered_work.action == LAYERED_DELETE_DUPLICATES) shortcut(64, "B", "Cancel");
        else if (layered_work_can_go_back(b->layered_work.action))
            shortcut(64, "B", b->layered_work.back_requested ? "Returning when ready" : "Back");
        return;
    }
#endif
    if (b->dialog == DIALOG_SAVE_BACKUP && b->backup_queued) return;
    const int launcher = 1856 - shortcut_width("+", "Launcher");
    if (b->dialog != DIALOG_LAYERED && b->dialog < DIALOG_SWITCH_SAVES) shortcut(launcher, "+", "Launcher");
#ifndef IZ_PREVIEW
    if (b->dialog == DIALOG_EXTERNAL_SOURCES || b->dialog == DIALOG_EXTERNAL_GAMES) {
        const ExternalLibrary *ext = &b->external;
        if (ext->delete_confirmation) {
            int next = shortcut(64, "B", "Cancel");
            shortcut(next, "A", "Delete folder");
            return;
        }
        if (ext->job && ext->job->copy_name[0]) {
            shortcut(64, "B", ext->job->file_action == USB_FILE_REMOVE_UNFINISHED ? "Cancel removal" :
                     ext->job->file_action == USB_FILE_PLAY_NUP ? "Cancel launch" :
                     usb_install_to_sd(ext->job->file_action) ? "Cancel preparation" :
                     ext->job->file_action == USB_FILE_IMPORT_MOD ? "Cancel import" : "Cancel copy");
            return;
        }
        int next = shortcut(64, "B", "Back");
        if (b->dialog == DIALOG_EXTERNAL_SOURCES) {
            next = shortcut(next, "A", "Open");
            if (ext->source_row == LIBRARY_SOURCE_PC) shortcut(next, "Y", "Server address");
        } else if (ext->review) {
            shortcut(next, "A", ext->review->needs_grant ? "Allow once" : "Continue");
        } else if (ext->file_path[0]) {
            const char *context = !ext->mod_picker && ext->has_usb_game ? "Install on SD" : NULL;
            if (ext->files.count) {
                const UsbFileRow *row = &ext->files.rows[ext->file_selected];
                const bool folder = row->directory;
                next = shortcut(next, "A", folder ? "Open folder" : ext->mod_picker ? "Install mod" : iz_usb_nup_candidate(row->name) ?
                                "Play from USB" : iz_usb_prepare_candidate(row->name) ?
                                (ext->prep_confirmation[0] ? "Keep and retry" : "Prepare on SD") : "File info");
                if (!ext->mod_picker && !context && folder && iz_usb_unfinished_name(ext->file_path, row->name))
                    context = "Remove unfinished";
                else if (!ext->mod_picker && !context && !folder && iz_usb_dump_candidate(row->name))
                    context = "Copy to SD";
            }
            if (!ext->job) {
                next = shortcut(next, "X", "Refresh");
                if (!ext->mod_picker) next = shortcut(next, "Y", "Filter");
                if (context) next = shortcut(next, "ZR", context);
                if (ext->files.count > FILE_PAGE) shortcut(next, "L/R", "Page");
            }
        } else {
            if (!ext->job && external_total(ext)) {
                if (ext->selected < ext->count) {
                    const IzExternalGame *game = &ext->items[ext->selected];
                    next = shortcut(next, "A", ext->kind == IZ_EXTERNAL_USB && game->title >> 56 == 1 &&
                                    (game->kind == 1 || game->kind == 4) ? "Install on SD" : "Play");
                    next = shortcut(next, "Y", "Options");
                } else {
                    const char *name = usb_archive_name(&ext->archives.rows[ext->selected - ext->count]);
                    if (iz_usb_nup_candidate(name)) next = shortcut(next, "A", "Play from USB");
                    else if (iz_usb_prepare_candidate(name))
                        next = shortcut(next, "A", ext->prep_confirmation[0] ? "Keep and retry" : "Prepare on SD");
                    next = shortcut(next, "Y", "Copy to SD");
                }
            }
            next = shortcut(next, "X", "Refresh");
            if (ext->kind == IZ_EXTERNAL_USB) shortcut(next, "R", "Browse files");
        }
        return;
    }
#endif
    if (b->dialog == DIALOG_SWITCH_CONTENT) {
        int next = shortcut(64, "B", "Back");
        if (b->switch_update_toggle) next = shortcut(next, "A", "Toggle update");
        shortcut(next, "X", "Refresh");
        return;
    }
    if (b->dialog == DIALOG_NUP_ADDONS) {
        int next = shortcut(64, "B", "Back");
        shortcut(next, "A", b->nup_dlc_unreadable ? "Retry" : b->settings.dlc_enabled ? "Turn off" : "Turn on");
        return;
    }
    if (b->dialog == DIALOG_STORAGE) {
        if (b->storage_verifying) shortcut(64, "B", b->storage_action == STORAGE_VERIFY ? "Cancel check" : "Pause");
        else if (b->storage_confirm) {
            int next = shortcut(64, "B", "Cancel");
            shortcut(next, "A", b->storage_action == STORAGE_UNDO ? "Restore prepared copy" : "Confirm cleanup");
        }
        else if (!b->storage_scan) {
            int next = shortcut(shortcut(64, "B", "Back"), "X", "Refresh");
            if (b->storage_target[0]) {
                if (b->storage_pending) next = shortcut(next, "ZL", "Restore parked copy");
                else next = shortcut(next, "Y", "Verify prepared copy");
                shortcut(next, "R", b->storage_pending ? "Resume cleanup" : "Free prepared space");
            }
        }
        return;
    }
    if (b->dialog == DIALOG_SD_PARTS) {
        if (b->parts_running) shortcut(64, "B", "Cancel");
        else if (b->parts_finished) {
            int next = shortcut(64, "B", "Back");
            if (b->parts_result.status == IZ_SD_PARTS_LARGE_CONFIRM)
                next = shortcut(next, "A", "Try one file on exFAT");
            if (b->parts_result.status != IZ_SD_PARTS_OK) next = shortcut(next, "Y", "Choose a new name");
            if (b->parts_pending_exists) shortcut(next, "X", "Inspect unfinished work");
        } else {
            int next = shortcut(shortcut(64, "B", "Back"), "A", "Start");
            if (!b->parts_join) shortcut(next, "L/R", "Part size");
        }
        return;
    }
    if (b->dialog == DIALOG_NUP_PLAY) {
        shortcut(shortcut(64, "B", "Back"), "A", "Select");
        return;
    }
    if (b->dialog == DIALOG_NUP_PREPARE) {
        if (b->nup_rebuild_confirm) {
            const int next = shortcut(64, "A", "Keep old copy and rebuild");
            shortcut(next, "B", "Back");
        } else if (b->nup_running || b->nup_starting) shortcut(64, "B", "Cancel");
        else if (b->nup_checking) shortcut(64, "B", "Cancel check");
        else if (b->nup_retiring) shortcut(64, "B", "Back when ready");
        else {
            int next = shortcut(64, "B", "Back");
            if (b->nup_ready) next = shortcut(next, "A", b->nup_intent == NUP_INTENT_PLAY ?
                                               "Prepare & Play" : b->nup_intent == NUP_INTENT_MODS ?
                                               "Prepare & Open Mods" : b->nup_intent == NUP_INTENT_SETTINGS ?
                                               "Prepare & Open Settings" : "Prepare files");
            if (b->nup_rebuildable) next = shortcut(next, "A", "Rebuild prepared copy");
            if (b->nup_check_retry) next = shortcut(next, "A", "Check again");
            if (b->nup_success || b->nup_existing) {
                if (!b->nup_verify_failed) {
                    next = shortcut(next, "A", b->nup_intent == NUP_INTENT_SETTINGS ?
                                    "Open LayeredFS settings" : "Start with LayeredFS");
                    if (b->nup_intent != NUP_INTENT_PLAY) next = shortcut(next, "Y", "Open mods");
                }
                next = shortcut(next, "ZR", "Verify RomFS");
            }
            if (b->nup_intent == NUP_INTENT_PLAY && b->nup_source[0])
                next = shortcut(next, "Y", "Play once with Direct loader");
            if (b->nup_verify_failed || b->nup_rebuildable || b->nup_unready || b->nup_orphan.present || b->nup_retained[0])
                shortcut(next, "X", "Inspect files");
            if (b->nup_orphan.present && b->nup_orphan.verified && b->nup_orphan.count == 1)
                shortcut(next, "A", "Preserve and retry");
        }
        return;
    }
    if (b->dialog == DIALOG_SAVE_HISTORY) {
        int next = shortcut(64, "B", "Back");
        if (b->history_job != HISTORY_NO_ACTION) return;
        if (b->history_list_loading || b->history_list_failed) {
            next = shortcut(next, "L/R", "Change slot");
            if (b->history_list_failed) shortcut(next, "A", "Retry");
            return;
        }
        if (b->history_policy) {
            next = shortcut(next, "A", "Save policy");
        } else if (b->history_target) {
            next = shortcut(next, "A", b->history_confirmable & (1u << b->history_target) ? "Confirm" : "Restore");
        } else if (b->history_menu) {
            next = shortcut(next, "A", "Select");
        } else if (!b->history_details) {
            HistoryAction rows[HISTORY_ACTION_COUNT];
            if (history_actions(&b->history, b->history_cursor, rows)) next = shortcut(next, "Y", "Actions");
            next = shortcut(next, "L/R", "Change slot");
            if (b->history.count) next = shortcut(next, "A", "Details");
        }
        return;
    }
    if (b->dialog == DIALOG_OPTIONS && b->game_option == GAME_OPTION_IZ2S && game_option_visible(b, GAME_OPTION_IZ2S)) {
        int next = shortcut(64, "B", "Back");
        next = shortcut(next, "A", b->shortcut_published ? "Refresh shortcut" : "Add shortcut");
        next = shortcut(next, "X", b->shortcut_published ? "Mark as tested" : "Add as tested");
        if (b->shortcut_published) shortcut(next, "Y", "Remove shortcut");
        return;
    }
    if (b->dialog == DIALOG_OPTIONS && b->game_option == GAME_OPTION_LAUNCH && can_try_layered(b)) {
        int next = shortcut(64, "A", "Open");
        next = shortcut(next, "B", "Back");
        shortcut(next, "X", "Try LayeredFS once");
        return;
    }
    if (b->dialog == DIALOG_DIRECT_SLOT) {
        int next = shortcut(64, "B", "Back");
        if (!b->switch_saves_loading) shortcut(next, "A", "Use slot");
        return;
    }
    if (b->dialog == DIALOG_SWITCH_SAVES) {
        int next = shortcut(64, "B", "Back");
        next = shortcut(next, "X", "Slot history");
        if (!b->switch_saves_loading && b->direct_slot) next = shortcut(next, "Y", "Direct slot");
        if (b->options_game.nup) next = shortcut(next, "R", "LayeredFS saves");
        if (b->switch_save_count) {
            shortcut(next, "A", "Open folder");
        }
        return;
    }
#ifndef IZ_PREVIEW
    if (b->dialog == DIALOG_LAYERED) {
        const IzLayeredScreen screen = b->layered.screen;
        const bool launch = iz_layered_launch_only(&b->layered);
        int next = shortcut(64, "B", screen == IZ_LFS_EXTRACTING ? "Cancel preparation" :
                            screen == IZ_LFS_MODSETS && b->layered.mods_loaded && iz_modsets_dirty() ? "Save & back" : "Back");
        if (screen == IZ_LFS_HOME_TITLES || screen == IZ_LFS_HOME_VERSIONS || screen == IZ_LFS_HOME_PACKS) {
            const bool versions = screen == IZ_LFS_HOME_VERSIONS;
            const int count = versions ? iz_home_versions_count() :
                screen == IZ_LFS_HOME_PACKS ? iz_home_packs_count() : iz_home_titles_count();
            if (count) {
                const char *label = versions && !iz_home_version_current(b->layered.cursor) ? "Details" :
                    screen == IZ_LFS_HOME_PACKS ? "Review pack" : "Open";
                next = shortcut(next, "A", label);
            }
            next = shortcut(next, "X", "Refresh");
            if (screen == IZ_LFS_HOME_PACKS) shortcut(next, "Minus", "Mod archives");
            return;
        }
        if (screen == IZ_LFS_PATCHES) {
            if (iz_patch_catalog_count()) next = shortcut(next, "A", "Details");
            shortcut(next, "X", "Rescan");
            return;
        }
        if (screen == IZ_LFS_PATCH_SOURCE) {
            shortcut(next, "X", "Refresh");
            return;
        }
        if (screen == IZ_LFS_PATCH_DETAIL) {
            next = shortcut(next, "Y", "Package source");
            if (iz_patch_catalog_can_toggle(b->layered.cursor))
                shortcut(next,"X",iz_patch_catalog_held(b->layered.cursor)?"Restore selection":"Pause patch");
            return;
        }
        if (screen == IZ_LFS_PATCH_CONFIRM) { shortcut(next,"A","Confirm selection"); return; }
        if (screen == IZ_LFS_HOME_CONFIRM) { shortcut(next, "A", "Confirm HOME change"); return; }
        if (screen == IZ_LFS_MOD_UPLOAD) { shortcut(next, "A", "Open"); return; }
        if (screen == IZ_LFS_MODZIP || screen == IZ_LFS_MODZIP_CONFIRM) {
            if (screen == IZ_LFS_MODZIP_CONFIRM || iz_modarchives_count())
                next = shortcut(next, "A", screen == IZ_LFS_MODZIP ? "Inspect archive" : "Install resources");
            if (screen == IZ_LFS_MODZIP) {
                if (iz_modarchives_count()) next = shortcut(next, "X", "Delete archive");
                shortcut(next, "Y", "Add mods");
            }
            return;
        }
        if (screen == IZ_LFS_MOD_DELETE) { shortcut(next, "A", "Delete"); return; }
        if (screen == IZ_LFS_PREPARE_IMAGE) { shortcut(next,"A","Save and prepare"); return; }
        if (screen == IZ_LFS_ARCHIVE_RECOVERY) { shortcut(next, "A", "Keep files and retry"); return; }
        if (screen == IZ_LFS_CLEAN_CONFIRM) { shortcut(next, "A", "Launch once"); return; }
        if (screen == IZ_LFS_MODPROFILES) {
            next = shortcut(next, "A", b->layered.cursor ? "Apply" : "Save new");
            next = shortcut(next, "L/R", "Slot binding");
            if (b->layered.cursor) {
                next = shortcut(next, "X", "Replace"); shortcut(next, "Y", "Delete");
            }
            return;
        }
        if (screen == IZ_LFS_MODPROFILE_DELETE || screen == IZ_LFS_MODPROFILE_REPLACE) { shortcut(next, "A", "Confirm"); return; }
        if (screen == IZ_LFS_MODFILES) {
            const IzModFiles *files = b->mod_files.result;
            if (files && *iz_modfiles_about(files)) next = shortcut(next, "A", "Read about.txt");
            if (files || b->mod_files.unavailable) shortcut(next, "X", "Refresh");
            return;
        }
        if (screen == IZ_LFS_MODS_MENU) { shortcut(next, "A", "Open"); return; }
        if (screen == IZ_LFS_SAVED_DATA) {
            next = shortcut(next, "A", b->layered.cursor == IZ_LAYERED_IMPORT_ROW ? "Review copy" : "Change");
            next = shortcut(next, "X", "Save & back");
            if (b->game_option == GAME_OPTION_SAVES && b->layered_parent == DIALOG_OPTIONS && !b->layered_options.active)
                shortcut(next, "R", b->options_game.nup ? "Direct saves" : "Browse save files");
            return;
        }
        if (screen == IZ_LFS_MODSETS) {
            if (!b->layered.mods_loaded) { shortcut(next, "X", "Retry"); return; }
            const int row = b->layered.cursor, count = iz_modsets_count();
            if (row < count) {
                if (!iz_modset_missing(row) || iz_modset_selected(row))
                    next = shortcut(next, "A", iz_modset_selected(row) ? "Disable" : "Enable");
                next = shortcut(next, "X", "Files");
            } else if (row == count) {
                if (b->layered.atmosphere.program)
                    next = shortcut(next, "A", b->layered.atmosphere.enabled ? "Disable" : "Enable");
                next = shortcut(next, "X", "Details");
            } else next = shortcut(next, "A", "Add mods");
            if (!b->layered.external.title) next = shortcut(next, "Y", "More");
            if (row < count && count > 1) shortcut(next, "L/R", "Priority");
            return;
        }
        if (screen == IZ_LFS_ATMOSPHERE) {
            if (b->layered.atmosphere.program)
                next = shortcut(next, "A", b->layered.atmosphere.enabled ? "Disable" : "Enable");
            shortcut(next, "X", "Refresh");
            return;
        }
        if (screen == IZ_LFS_GAME_ERROR || screen == IZ_LFS_DONOR_ERROR) {
            if (screen == IZ_LFS_DONOR_ERROR) next = shortcut(next, "A", "Choose donor");
            if (b->layered_entry.name[0] && b->layered.path[0]) next = shortcut(next, "R", "Open log");
            if (layered_error_can_play_direct(b)) shortcut(next, "Y", "Play once with Direct loader");
            return;
        }
        if (screen != IZ_LFS_EXTRACTING && screen != IZ_LFS_DELETE_DUPLICATES) {
            const char *action = screen == IZ_LFS_DUPLICATES ? "Mark" : "Select";
            if (launch && screen == IZ_LFS_CHOOSE_DONOR) action = "Use donor";
            if (launch && screen == IZ_LFS_EXTRACT) action = "Prepare game";
            if (screen == IZ_LFS_MODSETS) action = "Toggle";
            if (screen == IZ_LFS_CONFIRM_COPY) action = "Confirm";
            if (screen == IZ_LFS_MESSAGE) action = "OK";
            if (screen == IZ_LFS_RETURN_CONFIRM) action = "Return game files";
            if (screen == IZ_LFS_CONFIRM_BITS || screen == IZ_LFS_CONFIRM_SERVICES) action = "Continue";
            if (screen == IZ_LFS_CONFIRM_SAVE) action = "Back up, enlarge and launch";
            if (screen == IZ_LFS_CONFIRM_ROUTE) action = "Check again";
            if (layered_donor_confirmation(screen) && !b->layered.preview_ready) action = "Review launch";
            next = shortcut(next, "A", action);
        }
        if (screen == IZ_LFS_SETTINGS || screen == IZ_LFS_DEFAULTS) next = shortcut(next, "X", "Save & back");
        if (screen == IZ_LFS_MODSETS) next = shortcut(next, "X", "Save settings");
        if (screen == IZ_LFS_CONFIRM_ROUTE && b->layered.preview_ready) next = shortcut(next, "X", "Use donor once");
        if (screen == IZ_LFS_MODSETS) {
            next = shortcut(next, "Y", "Files and conflicts");
            shortcut(next, "Plus", "Atmosphere folder");
            return;
        }
        if (screen == IZ_LFS_SETTINGS && !b->layered.nsz && !b->layered.external.title) next = shortcut(next, "L", "Library defaults");
        if (screen == IZ_LFS_DEFAULTS) next = shortcut(next, "ZR", "Check duplicates");
        if (screen == IZ_LFS_DUPLICATES) {
            next = shortcut(next, "X", "Review marked");
        }
        if (screen == IZ_LFS_DELETE_DUPLICATES) next = shortcut(next, "X", "Delete marked");
        if (screen != IZ_LFS_EXTRACTING && screen != IZ_LFS_RETURN_CONFIRM && screen != IZ_LFS_RETURN_SELECT && b->layered_entry.name[0]) shortcut(next, "Y", "Game options");
        return;
    }
#endif
    if (b->dialog == DIALOG_TRANSFER) {
        int next = shortcut(64, "B", b->transfer_mods ? "Stop & back" : "Hide");
        if (b->transfer_mods) {
            next = shortcut(next, "A", "Choose mods");
        }
        if (b->transfer_status == IZ_TRANSFER_RECEIVING) next = shortcut(next, "X", "Pause transfer");
        if (b->transfer_job) next = shortcut(next, "Y", "Cancel transfer");
        if (b->transfer_status != IZ_TRANSFER_RECEIVING && b->transfer_job && b->transfer_pending > 1)
            next = shortcut(next, "R", "Next paused transfer");
        if (!b->transfer_mods) next = shortcut(next, "L", "Stop receiver");
        if (b->transfer_queue.count > 3) shortcut(next, "↑/↓", "Queue");
        return;
    }
    if (b->dialog == DIALOG_CANCEL_TRANSFER) {
        const int next = shortcut(64, "A", "Discard partial data");
        shortcut(next, "B", "Back");
        return;
    }
    if (b->dialog == DIALOG_DIAGNOSTICS && b->diagnostic == DIAG_RECOVERY && b->recovery_retry) {
        const int next = shortcut(64, "A", "Retry recovery");
        shortcut(next, "B", "Back");
        return;
    }
    if (b->dialog == DIALOG_DIAGNOSTICS && b->diagnostic == DIAG_IMAGE) {
        int next = shortcut(64, "A", "Check game files");
        next = shortcut(next, "B", "Back");
        if (b->diagnostic_nup[0]) shortcut(next, "X", "Check source NUP");
        return;
    }
    if (b->dialog == DIALOG_GAME_LOG) {
        int next = shortcut(64, "B", "Back");
        next = shortcut(next, "X", "Export log");
#ifndef IZ_PREVIEW
        if (b->diagnostic == DIAG_LAST_GAME && b->return_snapshot.game)
            shortcut(next, "Y", "Back up this session");
        else if (b->log_profile_retry)
            shortcut(next, "Y", "Retry with profile");
#endif
        return;
    }
#ifndef IZ_PREVIEW
    if (b->dialog == DIALOG_RETURN_SNAPSHOT) {
        if (b->return_snapshot_finished) shortcut(64, "A / B", "Back");
        else {
            const int next = shortcut(64, "A", b->return_snapshot_message[0] ? "Retry snapshot" : "Game closed, back up");
            shortcut(next, "B", "Skip snapshot");
        }
        return;
    }
#endif
    if (b->dialog == DIALOG_LAUNCH_ERROR) {
        int next = shortcut(64, b->direct_launch_retry ? "B" : "A / B", "Close");
        if (b->direct_launch_retry) next = shortcut(next, "A", "Retry");
        if (can_retry_layered(b)) next = shortcut(next, "Y", "Try LayeredFS");
        shortcut(next, "X", "Open log");
        return;
    }
    if (b->dialog == DIALOG_HOST_REQUIRED || b->dialog == DIALOG_SAVE_BACKUP) {
        shortcut(64, "A / B", b->dialog == DIALOG_SAVE_BACKUP ? "Back" : "Close");
        return;
    }
    if (b->dialog == DIALOG_CONFIRM_COMPATIBILITY) {
        const int next = shortcut(64, "A", "Play");
        shortcut(next, "B", "Cancel");
        return;
    }
    if (b->dialog == DIALOG_ARCHIVES) {
        int next = shortcut(64, "B", "Back");
        if (b->archive_count) next = shortcut(next, "A", b->content_catalog ? "Manage content" : "Source folder");
        shortcut(next, "X", "Refresh");
        return;
    }
    if (b->dialog != DIALOG_NONE) {
        const bool confirm_delete = b->dialog == DIALOG_DELETE || b->dialog == DIALOG_DELETE_IMAGE ||
            b->dialog == DIALOG_DELETE_ALL_SAVES;
        const bool reset = b->dialog == DIALOG_SETTINGS && b->game_setting == GAME_SETTING_RESET;
        const bool toggle = b->dialog == DIALOG_SETTINGS && b->game_setting == GAME_SETTING_NATIVE_NVN;
        const bool select = b->dialog == DIALOG_ROOM || b->dialog == DIALOG_EXEFS ||
            b->dialog == DIALOG_REPORTED_MEMORY || b->dialog == DIALOG_LANGUAGE || b->dialog == DIALOG_CONFIRM_SETTINGS ||
            b->dialog == DIALOG_GLOBAL_LANGUAGE || b->dialog == DIALOG_CONFIRM_GLOBAL;
        const char *action = select ? "Select" :
            confirm_delete ? "Delete" : reset ? "Reset" :
            toggle || (b->dialog == DIALOG_GLOBAL_SETTINGS && b->global_setting != GLOBAL_LANGUAGE && b->global_setting != GLOBAL_HOME_MODS) ? "Change" : "Open";
        int next = shortcut(64, "A", action);
        const bool changed = (b->dialog == DIALOG_SETTINGS && settings_dirty(b)) ||
                             (b->dialog == DIALOG_GLOBAL_SETTINGS && global_settings_dirty(b));
        const bool review = b->dialog == DIALOG_GLOBAL_SETTINGS && review_global_settings(b);
        next = shortcut(next, "B", !changed ? "Back" : review ? "Review changes" : "Save & back");
        if (changed) next = shortcut(next, "Y", "Discard changes");
        if (b->dialog == DIALOG_SETTINGS && b->game_setting < GAME_SETTING_RESET)
            shortcut(next, "X", "Reset this setting");
        if (b->dialog == DIALOG_EXEFS) shortcut(next, "L/R", "128 MiB");
        if (b->dialog == DIALOG_REPORTED_MEMORY) {
            next = shortcut(next, "L/R", "1024 MiB");
            if (!b->settings.reported_mib) next = shortcut(next, "X", "Toggle learning");
            if (b->settings.learned.next || b->settings.learned.good_mask || b->settings.learned.blocked)
                shortcut(next, "Y", "Forget learned value");
        }
        return;
    }
    const bool library = b->view == VIEW_LIBRARY, saves = b->view == VIEW_SAVES;
    const bool switch1_file = b->view == VIEW_FILES && b->count && b->items[b->selected].switch1;
    int next = 64;
    if (b->count && (!saves || b->items[b->selected].directory)) {
        const Entry *entry = &b->items[b->selected];
        const bool details = !saves && (host_blocks_game(b, entry) || entry->incomplete ||
                                         (entry->needs_exefs && !entry->switch1));
        next = shortcut(next, "A", details ? "Details" : library ? "Play" : "Open");
    }
    next = shortcut(next, "B", "Back");
    next = shortcut(next, "X", "Refresh");
    if (library_game(b) || switch1_file) next = shortcut(next, "Y", "Options");
    else if (library) next = shortcut(next, "Y", "Diagnostics");
    else if (b->view == VIEW_FILES) next = shortcut(next, "Y", "Filter");
    if (saves && b->count) next = shortcut(next, "Y", "Delete");
    if (!saves) {
        char label[36] = "Transfers";
        if (b->transfer_status == IZ_TRANSFER_RECEIVING && b->total)
            snprintf(label, sizeof(label), "%s %u%%", ui_label("Transfers"), (unsigned)(100 * b->received / b->total));
        next = shortcut(next, "ZR", label);
    }
    if (library && b->selected < b->count &&
        (game_option_available(&b->items[b->selected], GAME_OPTION_MODS) ||
         game_option_available(&b->items[b->selected], GAME_OPTION_UPDATES)))
        next = shortcut(next, "L Stick", "Game content");
    shortcut(next, "R Stick", "Settings");

    if (!saves || !b->switch_saves_active) {
        const char *mode = library ? "Sources" : "Games";
        shortcut(launcher - 43 - shortcut_width("−", mode), "−", mode);
    }
}

static void paint_footer(void) {
    rect(64, 982, 1792, 1, OUTLINE);
    if (!footer_count) return;
    unsigned order[20], count = 0;
    // Primary action and Back occupy the same positions across all pages.
    const char *primary[] = {"A", "B"};
    for (unsigned key = 0; key < sizeof primary / sizeof *primary; ++key)
        for (unsigned i = 0; i < footer_count; ++i)
            if (!footer_shortcuts[i].right && !strcmp(footer_shortcuts[i].key, primary[key])) order[count++] = i;
    for (unsigned i = 0; i < footer_count; ++i)
        if (!footer_shortcuts[i].right && strcmp(footer_shortcuts[i].key, "A") && strcmp(footer_shortcuts[i].key, "B")) order[count++] = i;
    // The view switch and launcher remain on the right in every language.
    for (unsigned i = footer_count; i-- > 0;)
        if (footer_shortcuts[i].right) order[count++] = i;
    int fixed = 0, labels = 0;
    for (unsigned i = 0; i < count; ++i) {
        const FooterShortcut *item = &footer_shortcuts[order[i]];
        fixed += keycap_width(item->key) + 10;
        labels += text_width(item->label, FOOTER_TEXT);
    }
    int gap = count > 1 ? (1792 - fixed - labels) / (int)(count - 1) : 0;
    if (gap > 37) gap = 37;
    if (gap < 12) gap = 12;
    const int available = 1792 - fixed - gap * (int)(count - 1);
    int x = 64;
    for (unsigned i = 0; i < count; ++i) {
        const FooterShortcut *item = &footer_shortcuts[order[i]];
        const int key_width = keycap_width(item->key), key_text = text_width(item->key, BODY_TEXT);
        const int natural = text_width(item->label, FOOTER_TEXT);
        const int width = labels > available ? (int)((int64_t)natural * available / labels) : natural;
        if (item->right && (i == 0 || !footer_shortcuts[order[i-1]].right) && labels <= available)
            x += available - labels;
        rounded_panel(x, 1004, key_width, 36, 18, CONTROL, CONTROL);
        text(x + (key_width - key_text) / 2, 1010, item->key, TEXT, CONTROL, BODY_TEXT, key_text + 2);
        text(x + key_width + 10, 1010, item->label, MUTED, BG, FOOTER_TEXT, width);
        x += key_width + 10 + width + gap;
    }
}

static void draw_footer(const Browser *b) {
    footer_count = 0;
    collect_footer(b);
    paint_footer();
}

static const char *transfer_label(IzTransferStatus status) {
    switch (status) {
        case IZ_TRANSFER_FILE_LIMIT: return "Archive exceeds the filesystem's single-file limit";
        case IZ_TRANSFER_INSTALLING: return "Checking and installing mod…";
        case IZ_TRANSFER_INSTALLED: return "Mod installed. Choose it in Mods to enable it.";
        case IZ_TRANSFER_INSTALL_ERROR: return "Archive saved. Mod could not be installed.";
        case IZ_TRANSFER_READY: return "Waiting for a NUP, NSP, NSZ or XCI file";
        case IZ_TRANSFER_RECEIVING: return "Receiving file";
        case IZ_TRANSFER_DONE: return "Saved to SD:/Games/";
        case IZ_TRANSFER_SPLIT: return "Saved in parts to SD:/Games/";
        case IZ_TRANSFER_INTERRUPTED: return "Paused. Select the same file or parts to resume.";
        case IZ_TRANSFER_CANCELLED: return "Transfer cancelled. Partial data removed.";
        case IZ_TRANSFER_INVALID: return "Invalid or incomplete game archive";
        case IZ_TRANSFER_EXISTS: return "A file or folder with that name already exists.";
        case IZ_TRANSFER_NO_SPACE: return "The SD card is full.";
        case IZ_TRANSFER_DISK_ERROR: return "Could not write the SD card.";
        case IZ_TRANSFER_READ_ERROR: return "Could not verify saved data. Select the same file to retry.";
        case IZ_TRANSFER_LOCKED: return "Too many attempts. Stop the receiver to get a new code.";
        case IZ_TRANSFER_RESUME_ERROR: return "Saved transfer could not be verified.";
        default: return "The network disconnected.";
    }
}

static void draw_background(bool panels);

static void draw_transfer(const Browser *b) {
    rounded_panel(300, 190, 1320, 744, 24, PANEL, 0x111a2a);
    const int x = 348, width = 1224;
    text(x, 220, ui_label(b->transfer_mods ? "Mod transfers" : "Transfers"), TEAL, PANEL, BODY_TEXT, width);
    const char *title = b->transfer_mods ? b->transfer_game :
        b->transfer_name[0] ? b->transfer_name : ui_label("Game files");
    text(x, 263, title, TEXT, PANEL, TITLE_TEXT, width);
    text(x, 323, b->transfer_directory, MUTED, PANEL, FOOTER_TEXT, width);
    rect(x, 365, width, 1, OUTLINE);
    text(x, 382, ui_label("Open in a web browser on the same network."), MUTED, PANEL, FOOTER_TEXT, width);
    text(x, 416, b->address, TEXT, PANEL, TITLE_TEXT, 942);
    char code[40];
    snprintf(code, sizeof code, "PIN  %s", b->code);
    text(1302, 416, code, TEAL, PANEL, TITLE_TEXT, 270);
    if (b->transfer_mods && b->transfer_name[0])
        text(x, 477, b->transfer_name, TEXT, PANEL, BODY_TEXT, width);
    const char *status = b->transfer_mods && b->transfer_status == IZ_TRANSFER_READY ? "Waiting for a mod archive" :
        b->transfer_mods && b->transfer_status == IZ_TRANSFER_DONE ? "Archive saved. Open Mods to finish installation." :
        b->transfer_status == IZ_TRANSFER_INSTALL_ERROR && b->transfer_install_message[0] ? b->transfer_install_message :
        b->transfer_mods && b->transfer_status == IZ_TRANSFER_INVALID ? "Invalid or incomplete mod archive" : transfer_label(b->transfer_status);
    if (b->total) {
        char percent[16], received[40], total[40], size[88], metrics[160];
        snprintf(percent, sizeof percent, "%u%%", (unsigned)(100 * b->received / b->total));
        bytes_label(received, sizeof received, b->received);
        bytes_label(total, sizeof total, b->total);
        snprintf(size, sizeof size, "%s / %s", received, total);
        text(x, 523, percent, TEXT, PANEL, TITLE_TEXT, 175);
        text(x + 190, 537, size, MUTED, PANEL, BODY_TEXT, 480);
        if (b->transfer_status == IZ_TRANSFER_RECEIVING && b->transfer_speed && b->transfer_eta != UINT64_MAX) {
            char speed[40]; bytes_label(speed, sizeof speed, b->transfer_speed);
            snprintf(metrics, sizeof metrics, "%s/s  ·  %s %llu:%02llu", speed, ui_label("Time left"),
                (unsigned long long)(b->transfer_eta / 60), (unsigned long long)(b->transfer_eta % 60));
        } else snprintf(metrics, sizeof metrics, "%s", ui_label(b->transfer_status == IZ_TRANSFER_RECEIVING ?
            "Measuring speed…" : b->transfer_status == IZ_TRANSFER_INSTALLING ? "Installing…" :
            b->transfer_status == IZ_TRANSFER_DONE || b->transfer_status == IZ_TRANSFER_SPLIT || b->transfer_status == IZ_TRANSFER_INSTALLED ? "Completed" :
            b->transfer_status == IZ_TRANSFER_INTERRUPTED ? "Paused" : ""));
        text(x + 710, 537, metrics, TEAL, PANEL, FOOTER_TEXT, width - 710);
        rounded_panel(x, 586, width, 16, 8, CONTROL, CONTROL);
        const int filled = (int)(width * b->received / b->total);
        if (filled) rect(x, 586, filled, 16, TEAL);
    }
    text(x, 618, ui_label(status), b->transfer_status >= IZ_TRANSFER_INVALID &&
         b->transfer_status != IZ_TRANSFER_INSTALLING && b->transfer_status != IZ_TRANSFER_INSTALLED ? GOLD : MUTED, PANEL, BODY_TEXT, width);
    const IzTransferQueue *queue = &b->transfer_queue;
    const unsigned first = b->transfer_queue_page * 3;
    for (unsigned i = first; i < queue->count && i < first + 3; ++i) {
        const IzTransferQueueItem *item = &queue->items[i];
        const char *states[] = {"Waiting", "Receiving file", "Saved", "Paused", "Failed", "Cancelled", "Installing…", "Installed"};
        const int y = 674 + 43 * (int)(i - first);
        char label[IZ_TRANSFER_NAME_CAP + 16];
        snprintf(label, sizeof label, "%u. %s", i + 1, item->name);
        text(x, y, label, TEXT, PANEL, FOOTER_TEXT, 895);
        const char *state = ui_label(item->state <= IZ_QUEUE_INSTALLED ? states[item->state] : "Waiting");
        text(x + 920, y, state, item->state == IZ_QUEUE_FAILED ? GOLD : TEAL, PANEL, FOOTER_TEXT, 304);
    }
    if (queue->count) {
        char count[180]; unsigned saved = 0;
        for (unsigned i = 0; i < queue->count; ++i) saved += queue->items[i].state == (b->transfer_mods ? IZ_QUEUE_INSTALLED : IZ_QUEUE_SAVED);
        snprintf(count, sizeof count, "%s: %u / %u  ·  %s %u–%u", ui_label(b->transfer_mods ? "Installed" : "Saved"), saved, queue->count,
            ui_label("Queue"), first + 1, queue->count < first + 3 ? queue->count : first + 3);
        text(x, 800, count, MUTED, PANEL, FOOTER_TEXT, width);
    }
    char visit[120], bytes[40];
    bytes_label(bytes, sizeof bytes, b->transfer_visit.bytes);
    snprintf(visit, sizeof visit, "Received this visit  ·  %u %s  ·  %s", b->transfer_visit.files,
             b->transfer_visit.files == 1 ? "file" : "files", bytes);
    text(x, 837, visit, MUTED, PANEL, FOOTER_TEXT, width);
    text(x, 880, ui_label(b->transfer_mods ? "Archives install automatically. Choose which mods to enable." :
         "Hide this screen to keep receiving in the background."), TEAL, PANEL, FOOTER_TEXT, width);
}

#include "menu_icons.inc"

// Shared geometry for settings, selectors, saved data and file lists.
enum { GAME_MENU_ROW_HEIGHT = 56, GAME_MENU_ROW_GAP = 4,
       GAME_MENU_ROW_STEP = GAME_MENU_ROW_HEIGHT + GAME_MENU_ROW_GAP, GAME_MENU_BODY_Y = 248,
       GAME_MENU_X = 524, GAME_MENU_WIDTH = 872, GAME_MENU_TITLE_Y = 100,
       GAME_MENU_SUBTITLE_Y = 172, GAME_MENU_CONTEXT_Y = 217, GAME_MENU_SECTION_GAP = 24 };

static void menu_page_frame(int x, int width, const char *title, const char *subtitle, IzMenuIcon icon) {
    draw_background(false);
    rounded_panel(x - 60, 73, width + 120, 878, 24, PANEL, 0x111a2a);
    const int inset = icon != MENU_ICON_NONE ? 72 : 0;
    if (icon != MENU_ICON_NONE)
        menu_icon(x, GAME_MENU_TITLE_Y + 6, icon, 48, menu_icon_color(icon));
    text(x + inset, GAME_MENU_TITLE_Y, ui_label(title), TEXT, PANEL, TITLE_TEXT, width - inset);
    text(x, GAME_MENU_SUBTITLE_Y, subtitle, MUTED, PANEL, BODY_TEXT, width);
}

static void game_menu_page(const char *title, const char *subtitle, IzMenuIcon icon) {
    menu_page_frame(GAME_MENU_X, GAME_MENU_WIDTH, title, subtitle, icon);
}

static void game_menu_icon_row_with_action(int y, const char *label, const char *detail, bool active,
                                           bool danger, IzMenuIcon icon, bool show_arrow) {
    const unsigned background = danger ? (active ? 0x482735 : 0x2e202b) : (active ? ACTIVE_CARD : CARD);
    const unsigned accent = danger ? DELETE_TEXT : TEAL;
    const unsigned edge = active ? accent : DELETE_EDGE;
    const int inset = danger ? 2 : 0;
    if (danger) rounded_panel(524, y, 872, GAME_MENU_ROW_HEIGHT, 10, edge, edge);
    rounded_panel(524 + inset, y + inset, 872 - 2 * inset, GAME_MENU_ROW_HEIGHT - 2 * inset, 10 - inset, background, background);
    if (active) rect(527, y + 8, 4, 40, accent);
    const bool illustrated = icon != MENU_ICON_NONE;
    if (illustrated) {
        const unsigned ink = menu_icon_color(icon), badge = menu_icon_badge(ink, active);
        rounded_panel(540, y + 6, 44, 44, 12, badge, badge);
        menu_icon(546, y + 12, icon, 32, ink);
        if (show_arrow)
            menu_icon(1352, y + 12, MENU_ICON_CHEVRON_RIGHT, 32, active ? accent : MUTED);
    }
    const int left = illustrated ? 600 : 544, width = illustrated ? 738 : 824;
    const int previous_clip = clip_bottom;
    if (clip_bottom > y + GAME_MENU_ROW_HEIGHT) clip_bottom = y + GAME_MENU_ROW_HEIGHT;
    text(left, y + (!*detail ? 14 : 4), label, active || danger ? accent : TEXT, background, BODY_TEXT, width);
    text(left, y + 30, detail, danger ? ALERT_INK : MUTED, background, DETAIL_TEXT, width);
    clip_bottom = previous_clip;
}

static void game_menu_icon_row(int y, const char *label, const char *detail, bool active, bool danger, IzMenuIcon icon) {
    game_menu_icon_row_with_action(y, label, detail, active, danger, icon, icon != MENU_ICON_FLASK_CONICAL);
}

static void game_menu_row(int y, const char *label, const char *detail, bool active, bool danger) {
    game_menu_icon_row(y, label, detail, active, danger, MENU_ICON_NONE);
}

static void unavailable_donor_row(int y, const char *label, const char *detail, bool active) {
    const unsigned fill = active ? ACTIVE_CARD : 0x1e2839;
    rounded_panel(524, y, 872, GAME_MENU_ROW_HEIGHT, 10, fill, fill);
    if (active) rect(527, y + 8, 4, 40, GOLD);
    text(544, y + 4, label, active ? TEXT : MUTED, fill, BODY_TEXT, 824);
    text(544, y + 30, detail, active ? GOLD : MUTED, fill, DETAIL_TEXT, 824);
}

static void recommended_donor_row(int y, const char *label, const char *detail, bool active) {
    const unsigned green = 0x8cdfae, fill = active ? 0x24493f : 0x1d3433;
    rounded_panel(524, y, 872, GAME_MENU_ROW_HEIGHT, 10, fill, fill);
    if (active) rect(527, y + 8, 4, 40, green);
    text(544, y + 4, label, active ? green : TEXT, fill, BODY_TEXT, 596);
    text(544, y + 30, detail, MUTED, fill, DETAIL_TEXT, 596);
    const int width = text_width("Recommended", DETAIL_TEXT) + 32;
    rounded_panel(1376 - width, y + 10, width, 36, 12, 0x28543f, 0x28543f);
    text(1392 - width, y + 15, "Recommended", green, 0x28543f, DETAIL_TEXT, width - 28);
}

#ifndef IZ_PREVIEW
#include "layered/draw.inc"
#include "sd_parts_draw.inc"
#include "nup_prepare_draw.inc"
#endif

static void draw_experiment_marker(int y) {
    rounded_panel(1345, y + 11, 34, 34, 17, HOST_WARNING_BG, HOST_WARNING_BG);
    text(1362 - text_width("!", BODY_TEXT) / 2, y + 16, "!", GOLD, HOST_WARNING_BG, BODY_TEXT, 24);
}

static void draw_game_options(const Browser *b, const Entry *current) {
    static const IzMenuIcon icons[GAME_OPTION_COUNT] = {
        [GAME_OPTION_SAVES] = MENU_ICON_SAVE, [GAME_OPTION_LAUNCH] = MENU_ICON_ROCKET,
        [GAME_OPTION_MODS] = MENU_ICON_PUZZLE, [GAME_OPTION_UPDATES] = MENU_ICON_DOWNLOAD,
        [GAME_OPTION_IZ2S] = MENU_ICON_MONITOR, [GAME_OPTION_SETTINGS] = MENU_ICON_SETTINGS_2, [GAME_OPTION_TOOLS] = MENU_ICON_WRENCH,
        [GAME_OPTION_STORAGE] = MENU_ICON_HARD_DRIVE,
        [GAME_OPTION_ARCHIVE] = MENU_ICON_ARCHIVE, [GAME_OPTION_SOURCE_FILES] = MENU_ICON_FILES,
        [GAME_OPTION_DIAGNOSTICS] = MENU_ICON_FILE_SEARCH, [GAME_OPTION_DIRECT_PROFILE] = MENU_ICON_USER_ROUND,
        [GAME_OPTION_BACKUP] = MENU_ICON_COPY, [GAME_OPTION_COMPATIBILITY] = MENU_ICON_FLASK_CONICAL,
        [GAME_OPTION_DELETE_IMAGE] = MENU_ICON_TRASH, [GAME_OPTION_DELETE_ALL_SAVES] = MENU_ICON_TRASH,
    };
    const char *labels[GAME_OPTION_COUNT] = {
        [GAME_OPTION_SAVES] = "Saved data",
        [GAME_OPTION_LAUNCH] = current->nup ? "Play options" : "Launch and donor",
        [GAME_OPTION_MODS] = "Mods",
        [GAME_OPTION_UPDATES] = current->switch1 ? "Game update" : "Add-on content",
        [GAME_OPTION_SETTINGS] = "Language and performance",
        [GAME_OPTION_IZ2S] = "Show in IZ2S",
        [GAME_OPTION_TOOLS] = "Advanced",
        [GAME_OPTION_STORAGE] = "SD card storage",
        [GAME_OPTION_ARCHIVE] = current->split ? "Join archive parts" : "Split archive",
        [GAME_OPTION_SOURCE_FILES] = "Source archives",
        [GAME_OPTION_DIAGNOSTICS] = "Diagnostics",
        [GAME_OPTION_DIRECT_PROFILE] = "Launch with a fallback profile",
        [GAME_OPTION_BACKUP] = "Back up saved data",
        [GAME_OPTION_COMPATIBILITY] = "Compatibility mode (experimental)",
        [GAME_OPTION_DELETE_IMAGE] = "Delete game image",
        [GAME_OPTION_DELETE_ALL_SAVES] = "Delete all saved data",
    };
    const char *details[GAME_OPTION_COUNT] = {
        [GAME_OPTION_SAVES] = "Slots, save files and history",
        [GAME_OPTION_LAUNCH] = can_try_layered(b) ? "X  Try LayeredFS once with separate saves" :
            current->nup ? "Choose Direct loader or LayeredFS" : "LayeredFS, microSD saves and slot",
        [GAME_OPTION_MODS] = "Choose translations, textures and mod profiles",
        [GAME_OPTION_UPDATES] = current->switch1 ? "Version and import status" : "Enable or disable DLC for Direct loader",
        [GAME_OPTION_SETTINGS] = "Language, graphics and memory",
        [GAME_OPTION_IZ2S] = b->shortcut_status[0] ? b->shortcut_status : "Add a shortcut to the IZ2S library",
        [GAME_OPTION_TOOLS] = "Storage, diagnostics and removal",
        [GAME_OPTION_STORAGE] = "View space used by this game, mods and recovery copies",
        [GAME_OPTION_ARCHIVE] = current->split ? "Combine verified parts into a new file" :
            "Create numbered parts in a separate folder",
        [GAME_OPTION_SOURCE_FILES] = "Inspect original files, updates and duplicate sources",
        [GAME_OPTION_DIAGNOSTICS] = "Check the image and read launch and crash logs",
        [GAME_OPTION_DIRECT_PROFILE] = "Choose a profile in case the system does not provide one",
        [GAME_OPTION_BACKUP] = "Copy the direct-loader save to a dated folder",
        [GAME_OPTION_COMPATIBILITY] = "Alternate runtime. Games may close unexpectedly.",
        [GAME_OPTION_DELETE_IMAGE] = current->loose ? "Remove this game's RomFS files" :
            "Remove the selected dump and all its parts",
        [GAME_OPTION_DELETE_ALL_SAVES] = "Clear all of this game's active saves on microSD",
    };
    unsigned shown[GAME_OPTION_COUNT], count = 0;
    for (unsigned i = 0; i < GAME_OPTION_COUNT; ++i) {
        if (!game_option_visible(b, i)) continue;
        shown[count++] = i;
    }
    const char *status = b->game_option == GAME_OPTION_DIRECT_PROFILE ? b->profile_status : NULL;
    const IzMenuIcon heading_icon = b->game_options_tools ? MENU_ICON_WRENCH : MENU_ICON_SETTINGS_2;
    game_menu_page(b->game_options_tools ? "Advanced" : "Game options", display_name(current), heading_icon);

    int y = GAME_MENU_BODY_Y;
    for (unsigned row = 0; row < count; ++row, y += GAME_MENU_ROW_STEP) {
        const unsigned i = shown[row];
        const bool danger = i >= GAME_OPTION_DELETE_IMAGE;
        game_menu_icon_row(y, ui_label(labels[i]), ui_label(details[i]), i == b->game_option, danger, icons[i]);
        if (i == GAME_OPTION_COMPATIBILITY) draw_experiment_marker(y);
    }
    if (status) text(544, y + 3, ui_label(status), GOLD, PANEL, FOOTER_TEXT, 824);
}

static bool game_setting_visible(const Entry *game, unsigned setting) {
    if (setting == GAME_SETTING_REPORTED)
        return !game->switch1 && !game->layered_only && (game->nup || game->loose);
    return true;
}

static void draw_game_settings(const Browser *b, const Entry *current) {
    static const IzMenuIcon icons[] = {MENU_ICON_LANGUAGES, MENU_ICON_MEMORY_STICK,
        MENU_ICON_CPU, MENU_ICON_MEMORY_STICK, MENU_ICON_MONITOR, MENU_ICON_ROTATE_CCW};
    char room[48], budget[48], language[96], reported[32] = "Auto";
    if (b->settings.reported_mib) snprintf(reported, sizeof reported, "%u MiB", b->settings.reported_mib);
    else if (b->settings.learned.enabled) snprintf(reported, sizeof reported, "Auto  ·  Learning on");
    snprintf(room, sizeof(room), "%u MiB total reserve", b->settings.room);
    if (b->settings.exefs_budget)
        snprintf(budget, sizeof(budget), "%u MiB", b->settings.exefs_budget);
    else snprintf(budget, sizeof(budget), "Auto (%u MiB per module)", IZ_EXEFS_MIN_MIB);
    if (b->settings.language == IZ_LANGUAGE_DEFAULT)
        snprintf(language, sizeof language, "Global default (%s)",
                 iz_game_language_label(b->original_global_settings.language));
    else snprintf(language, sizeof language, "%s", iz_game_language_label(b->settings.language));
    const char *labels[] = {"Language", "Loader room", "ExeFS budget", "Game-reported memory",
                            "Native NVN", "Reset to defaults"};
    const char *details[] = {language, room, budget, reported,
                             b->settings.native_nvn ? "On" : "Off", "Restore this game's default settings"};
    game_menu_page("Game settings", display_name(current), MENU_ICON_SETTINGS_2);
    int y = GAME_MENU_BODY_Y;
    for (unsigned i = 0; i <= GAME_SETTING_RESET; ++i) {
        if (!game_setting_visible(current, i)) continue;
        game_menu_icon_row(y, ui_label(labels[i]), ui_label(details[i]), i == b->game_setting, false, icons[i]);
        y += GAME_MENU_ROW_STEP;
    }
    if (settings_dirty(b))
        text(524, y + GAME_MENU_SECTION_GAP, ui_label("Unsaved changes"), GOLD, PANEL, FOOTER_TEXT, 872);
}

static void draw_settings_confirmation(const Browser *b, const Entry *current) {
    game_menu_page("Save changes?", display_name(current), MENU_ICON_SETTINGS_2);
    game_menu_icon_row(GAME_MENU_BODY_Y, ui_label("Save changes"), "Apply the new settings on the next launch", !b->settings_discard, false, MENU_ICON_CHECK);
    game_menu_icon_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP, ui_label("Discard changes"), "Keep the saved settings", b->settings_discard, false, MENU_ICON_X);
    if (min_room_for_settings(b) > b->settings.room) {
        char problem[96];
        snprintf(problem, sizeof(problem), "The ExeFS budget needs at least %u MiB of Loader room.",
                 min_room_for_settings(b));
        text(524, 625, problem, ALERT_INK, PANEL, FOOTER_TEXT, 872);
    } else if (b->settings_error) {
        text(524, 625, "Could not write the game settings to the SD card.", ALERT_INK, PANEL, FOOTER_TEXT, 872);
    } else if (b->settings.room > b->requested_room) {
        char change[116];
        snprintf(change, sizeof(change), "Loader room will increase to %u MiB for the %u MiB ExeFS budget.",
                 b->settings.room, b->settings.exefs_budget);
        text(524, 625, change, GOLD, PANEL, FOOTER_TEXT, 872);
    }
}

static void draw_language_picker(const Browser *b, const Entry *current) {
    const bool global = b->dialog == DIALOG_GLOBAL_LANGUAGE;
    const IzGameLanguage language = global ? b->global_settings.language : b->settings.language;
    menu_page_frame(444, 1032, global ? "Default game language" : "Game language",
                    global ? "Used by games set to Global default" : display_name(current), MENU_ICON_LANGUAGES);
    for (unsigned i = 0; i < (global ? IZ_LANGUAGE_DEFAULT : IZ_LANGUAGE_COUNT); ++i) {
        const int x = 444 + 524 * (i % LANGUAGE_COLUMNS), y = GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * (i / LANGUAGE_COLUMNS);
        const bool selected = i == language;
        const unsigned background = selected ? ACTIVE_CARD : CARD;
        rounded_panel(x, y, 508, GAME_MENU_ROW_HEIGHT, 10, background, background);
        if (selected) rect(x, y + 8, 4, 40, TEAL);
        text(x + 18, y + 14, iz_game_language_label((IzGameLanguage)i),
             selected ? TEAL : TEXT, background, BODY_TEXT, 472);
    }
    text(444, 887, !global && !current->switch1 && game_is_switch2(current) ?
         "Direct loader and LayeredFS use this language if the game supports it." :
         "Available translations depend on the game.", MUTED, PANEL, FOOTER_TEXT, 1032);
}

static void draw_global_settings(const Browser *b) {
    game_menu_page(b->dialog == DIALOG_CONFIRM_GLOBAL ? "Save global settings?" : "Global settings",
                   "Defaults for future launches", MENU_ICON_SETTINGS_2);
    if (b->dialog == DIALOG_CONFIRM_GLOBAL) {
        game_menu_icon_row(GAME_MENU_BODY_Y, ui_label("Save changes"), "Apply to future launches", !b->settings_discard, false, MENU_ICON_CHECK);
        game_menu_icon_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP, ui_label("Discard changes"), "Keep the saved settings", b->settings_discard, false, MENU_ICON_X);
        if (b->settings_error)
            text(524, 538, "Could not write settings to the SD card.", ALERT_INK, PANEL, FOOTER_TEXT, 872);
        return;
    }
    const IzLibrarySettings *s = &b->global_settings;
    char slot[64];
    snprintf(slot, sizeof slot, "Slot %u for games without saved launch settings", s->save_slot);
    game_menu_icon_row(GAME_MENU_BODY_Y, ui_label("Default game language"), iz_game_language_label(s->language), b->global_setting == GLOBAL_LANGUAGE, false, MENU_ICON_LANGUAGES);
    game_menu_icon_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP, ui_label("Default LayeredFS save slot"), slot, b->global_setting == GLOBAL_SAVE_SLOT, false, MENU_ICON_SAVE);
    game_menu_icon_row(GAME_MENU_BODY_Y + 2 * GAME_MENU_ROW_STEP, ui_label("Prepared copy replacement"),
                  s->auto_clean ? "Ask before replacing a previous copy" : "Keep all prepared copies",
                  b->global_setting == GLOBAL_AUTO_CLEAN, false, MENU_ICON_COPY);
    game_menu_icon_row(GAME_MENU_BODY_Y + 3 * GAME_MENU_ROW_STEP, ui_label("LayeredFS progress screens"), s->progress_screens ? "Detailed" : "Compact",
                  b->global_setting == GLOBAL_PROGRESS, false, MENU_ICON_LIST_CHECKS);
    game_menu_icon_row(GAME_MENU_BODY_Y + 4 * GAME_MENU_ROW_STEP, ui_label("External RomFS paths (this session)"), ui_label(b->draft_paths ? "On" : "Off"),
                  b->global_setting == GLOBAL_PATHS, false, MENU_ICON_FOLDER_OPEN);
    game_menu_icon_row(GAME_MENU_BODY_Y + 5 * GAME_MENU_ROW_STEP, ui_label("Installed game mods"), ui_label("Choose a HOME game and revision"), b->global_setting == GLOBAL_HOME_MODS, false, MENU_ICON_GAMEPAD_2);
    if (b->global_setting == GLOBAL_PROGRESS)
        text(524, GAME_MENU_BODY_Y + 6 * GAME_MENU_ROW_STEP + 24, "Choose how donor preparation and restoration are shown.", MUTED, PANEL, FOOTER_TEXT, 872);
    else if (b->global_setting == GLOBAL_PATHS) {
        const char *hint = b->paths_host_unavailable ? "Active host unavailable. Confirmation requires ready LayeredFS." :
            b->known_paths_file ? "Compatible fork on SD. Confirm only if it is the active host." :
            "Confirm only if the active host supports nx2.ini.";
        text(524, GAME_MENU_BODY_Y + 6 * GAME_MENU_ROW_STEP + 24, ui_label(hint), b->paths_host_unavailable ? GOLD : MUTED, PANEL, FOOTER_TEXT, 872);
    }
    if (global_settings_dirty(b)) text(524, GAME_MENU_BODY_Y + 6 * GAME_MENU_ROW_STEP + GAME_MENU_SECTION_GAP +
        ((b->global_setting == GLOBAL_PROGRESS || b->global_setting == GLOBAL_PATHS) ? 48 : 0), ui_label("Unsaved changes"), GOLD, PANEL, FOOTER_TEXT, 872);
}

static void draw_direct_slots(const Browser *b) {
    game_menu_page("Save slot", b->save_title, MENU_ICON_SAVE);
    text(GAME_MENU_X, GAME_MENU_CONTEXT_Y, "Direct loader / Saved data", TEAL, PANEL, FOOTER_TEXT, GAME_MENU_WIDTH);
    for (unsigned slot = 1; slot <= 9; ++slot) {
        char label[32]; snprintf(label, sizeof label, "Slot %u%s", slot, slot == b->direct_slot ? "  /  Active" : "");
        game_menu_icon_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * (slot - 1), label,
            b->direct_present & (1u << slot) ? "Direct loader  ·  Saved on microSD" : "Direct loader  ·  New playthrough",
            slot == b->direct_cursor, false, MENU_ICON_SAVE);
    }
    text(GAME_MENU_X, 824, b->switch_saves_loading ? "Saving slot selection…" :
        "Switching slots keeps each playthrough separate.", MUTED, PANEL, DETAIL_TEXT, GAME_MENU_WIDTH);
}

static void draw_switch_saves(const Browser *b) {
    game_menu_page("Saved data", b->save_title, MENU_ICON_SAVE);
    if (b->direct_slot) {
        char context[80]; snprintf(context, sizeof context, "Direct loader / Slot %u active", b->direct_slot);
        text(GAME_MENU_X, GAME_MENU_CONTEXT_Y, context, TEAL, PANEL, FOOTER_TEXT, GAME_MENU_WIDTH);
    }
    if (!b->switch_save_count) {
        text(524, 280, ui_label(b->switch_saves_loading ? "Reading…" : "No saved data on the SD card yet."),
             MUTED, PANEL, BODY_TEXT, 872);
        return;
    }
    const size_t first = b->switch_save_cursor / SWITCH_SAVE_PAGE * SWITCH_SAVE_PAGE;
    for (size_t i = first; i < b->switch_save_count && i < first + SWITCH_SAVE_PAGE; ++i) {
        const SwitchSaveFolder *slot = &b->switch_saves[i];
        const char *relative = strstr(slot->path, "/saves/");
        char note[576];
        const char *folder = relative ? relative + 1 : slot->path + 5;
        snprintf(note, sizeof note, "%s  ·  %s", !strncmp(folder, "saves/direct/", 13) ?
                 "Direct loader" : "LayeredFS", folder);
        game_menu_icon_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * (i - first), slot->label,
            note, i == b->switch_save_cursor, false, MENU_ICON_SAVE);
    }
    char page[48];
    snprintf(page, sizeof page, "%zu / %zu", b->switch_save_cursor + 1, b->switch_save_count);
    text(1396 - text_width(page, FOOTER_TEXT), 790, page, MUTED, PANEL, FOOTER_TEXT, 872);
}

#ifndef IZ_PREVIEW
#include "save_history_draw.inc"
#include "storage_draw.inc"
#endif

static void draw_launch_error(const IzLaunchError *error, bool offer_layered) {
    const int x = 410, width = 1100;
    rounded_panel(356, 174, 1208, 732, 24, PANEL, 0x111a2a);
    text(x, 221, "Game could not start", ALERT_INK, PANEL, TITLE_TEXT, width);
    rect(x, 295, width, 1, OUTLINE);
    const char *reason = error->reason ? error->reason : "No additional details were returned.";
    wrapped_title(x, 321, ui_label(reason), BODY_TEXT, width);

    char line[128];
    int y = 404;
    if (error->module) snprintf(line, sizeof(line), "%s  /  Module %s", error->stage, error->module);
    else snprintf(line, sizeof(line), "%s", error->stage);
    text(x, y, line, TEAL, PANEL, BODY_TEXT, width);
    y += 45;
    if (error->path[0]) {
        text(x, y, error->path, MUTED, PANEL, BODY_TEXT, width);
        y += 41;
    }
    if (error->title || error->result) {
        if (error->result) snprintf(line, sizeof(line), "Horizon result  0x%08lX", (unsigned long)error->result);
        else snprintf(line, sizeof(line), "Title ID  %016llX", (unsigned long long)error->title);
        text(x, y, line, MUTED, PANEL, BODY_TEXT, width);
        y += 41;
    }
    if (error->room) {
        char budget[24] = "Auto";
        if (error->saved_budget) snprintf(budget, sizeof(budget), "%u MiB", error->saved_budget);
        snprintf(line, sizeof(line), "Loader room  %u MiB  /  ExeFS budget  %s", error->room, budget);
        text(x, y, line, TEXT, PANEL, BODY_TEXT, width);
        y += 41;
    }
    if (error->total_limit) {
        snprintf(line, sizeof(line), "ExeFS limits  %u MiB per initialized module  /  %u MiB total",
                 error->initialized_limit, error->total_limit);
        text(x, y, line, MUTED, PANEL, BODY_TEXT, width);
        y += 41;
    }
    if (error->exefs.check) {
        snprintf(line, sizeof(line), "%s  /  Needs at least %u MiB  /  Limit %u MiB",
                 iz_exefs_check_label(error->exefs.check), iz_bytes_to_mib_ceil(error->exefs.required),
                 iz_bytes_to_mib_ceil(error->exefs.available));
        text(x, y, line, ALERT_INK, PANEL, BODY_TEXT, width);
    }
    if (offer_layered) {
        text(x, 725, "Y   Try LayeredFS", TEAL, PANEL, BODY_TEXT, width);
        text(x, 764, "One launch with a separate save slot. Direct saves stay unchanged.",
             MUTED, PANEL, FOOTER_TEXT, width);
    }
    rect(x, 816, width, 1, OUTLINE);
    text(x, 838, error->logged ? "Saved to " IZ_LAUNCH_LOG " beside the BreRun NRO." :
         "Could not write " IZ_LAUNCH_LOG " to the SD card.", MUTED, PANEL, FOOTER_TEXT, width);
}

static void draw_host_required(const Browser *b) {
    const int x = 462, width = 996;
    rounded_panel(406, 301, 1108, 390, 24, PANEL, 0x111a2a);
    rect(x, 348, 4, 51, GOLD);
    text(x + 21, 347, "Switch 2 host required", GOLD, PANEL, TITLE_TEXT, width - 21);
    text(x, 423, b->host_dialog_title, MUTED, PANEL, BODY_TEXT, width);
    rect(x, 483, width, 1, OUTLINE);
    text(x, 512, "BreRun is running inside a Switch 1 game.", TEXT, PANEL, BODY_TEXT, width);
    wrapped_title(x, 566, IZ_SWITCH2_HOST_INSTRUCTIONS, BODY_TEXT, width);
}

static void draw_diagnostics(const Browser *b, const Entry *current) {
    const int x = 222, width = 1474;
    const bool show_log = b->dialog == DIALOG_GAME_LOG;
    menu_page_frame(x, width, show_log ? diagnostic_labels[b->diagnostic] : "Diagnostics",
        show_log && (b->diagnostic == DIAG_PREVIOUS_GAME_LOG || b->diagnostic >= DIAG_CRASH) ? b->log_path :
        b->options_game.name[0] && current ? display_name(current) : IZ_NUP_TITLE, MENU_ICON_FILE_SEARCH);

    if (show_log) {
        const char *line = b->log.text;
        for (size_t i = 0; i < b->log_first; ++i) line = strchr(line, '\n') + 1;
        size_t shown = 0;
        for (; shown < DIAG_LOG_ROWS && *line; ++shown) {
            const char *end = line + strcspn(line, "\n");
            const size_t length = (size_t)(end - line);
            const char *visible = line + (b->log_column < length ? b->log_column : length);
            while (visible < end && ((unsigned char)*visible & 0xc0) == 0x80) ++visible;
            char row[512];
            size_t bytes = (size_t)(end - visible);
            if (bytes >= sizeof(row)) {
                bytes = sizeof(row) - 1;
                while (bytes && ((unsigned char)visible[bytes] & 0xc0) == 0x80) --bytes;
            }
            memcpy(row, visible, bytes);
            row[bytes] = 0;
            text(x, GAME_MENU_BODY_Y + 30 * (int)shown, row, TEXT, PANEL, FOOTER_TEXT, width);
            line = *end ? end + 1 : end;
        }
        if (b->log_export_name[0]) {
            char location[544];
            snprintf(location, sizeof(location), "Saved to SD:%s/", b->log_export_folder + sizeof("sdmc:") - 1);
            text(x, 869, location, TEAL, PANEL, FOOTER_TEXT, width);
            text(x, 903, b->log_export_name, TEXT, PANEL, FOOTER_TEXT, width);
        } else {
            char location[128];
            const char *section = b->log.tail_unavailable ? "  /  Showing the start (tail unavailable)" :
                b->log.cropped ? "  /  Showing the end of the file" : "";
            snprintf(location, sizeof(location), "Lines %zu-%zu of %zu%s", b->log_first + 1,
                     b->log_first + shown, b->log.lines, section);
            text(x, 869, location, MUTED, PANEL, FOOTER_TEXT, width);
            const char *status = b->diagnostic_status;
            if (!status && b->log_profile_retry) status = "This report shows a launch profile error.";
            if (status) text(x, 903, ui_label(status), ALERT_INK, PANEL, FOOTER_TEXT, width);
        }
        return;
    }

    unsigned rows[DIAG_COUNT], count = 0, selection = 0;
    for (unsigned i = 0; i < DIAG_COUNT; ++i) {
        if (!diagnostic_available(&b->options_game, i)) continue;
        if (i == b->diagnostic) selection = count;
        rows[count++] = i;
    }
    const unsigned first = selection / DIAG_VISIBLE * DIAG_VISIBLE;
    for (unsigned i = first; i < first + DIAG_VISIBLE && i < count; ++i) {
        const unsigned row = rows[i];
        const int y = GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * (int)(i - first);
        const bool active = i == selection;
        const unsigned background = active ? ACTIVE_CARD : CARD;
        rounded_panel(x, y, width, GAME_MENU_ROW_HEIGHT, 10, background, background);
        if (active) rect(x, y + 8, 4, 40, TEAL);
        text(x + 20, y + 14, ui_label(diagnostic_labels[row]), active ? TEAL : TEXT, background, BODY_TEXT, width - 52);
    }
    if (count > DIAG_VISIBLE) {
        char position[64];
        snprintf(position, sizeof position, "%u / %u", selection + 1, count);
        text(x + width - text_width(position, FOOTER_TEXT), 704, position, MUTED, PANEL, FOOTER_TEXT, width);
    }
    if (b->diagnostic_status)
        text(x, 704, b->diagnostic_status, b->diagnostic_ok ? TEAL : ALERT_INK, PANEL, FOOTER_TEXT,
             width - (count > DIAG_VISIBLE ? 110 : 0));
    else if (b->diagnostic == DIAG_LAYERED_LOG)
        text(x, 704, "Native game crashes are reported by Horizon after the launch request.", MUTED, PANEL, FOOTER_TEXT, width);
    else if (b->diagnostic == DIAG_RECOVERY)
        text(x, 704, ui_label(b->recovery_retry ? "Press A to retry the interrupted recovery." :
             "Close the game, then reopen BreRun to restore the donor."), MUTED, PANEL, FOOTER_TEXT, width);
    rect(x, 738, width, 1, OUTLINE);
    text(x, 776, b->diagnostic_host, TEXT, PANEL, BODY_TEXT, width);
    text(x, 824, b->diagnostic_memory, MUTED, PANEL, BODY_TEXT, width);
}

static void draw_dialog(const Browser *b, const Entry *current) {
    if (b->dialog == DIALOG_ARCHIVES) {
        rounded_panel(68, 127, 1784, 830, 24, PANEL, 0x111a2a);
        text(105, 154, ui_label(b->content_catalog ? "Game content" : "Source archives"), TEXT, PANEL, TITLE_TEXT, 1450);
        char heading[120];
        snprintf(heading, sizeof heading, "%zu · %s", b->archive_count,
                 ui_label(b->content_catalog ? "Choose a game to manage its content" : "Original files, updates and duplicates"));
        text(106, 207, heading, MUTED, PANEL, BODY_TEXT, 1450);
        const size_t page = 7, first = b->archive_cursor / page * page;
        if (!b->archive_count) text(106, 293, ui_label(b->content_catalog ? "No games with manageable content found." : "No source files found. Press X to refresh the library."), MUTED, PANEL, BODY_TEXT, 1600);
        for (size_t row = 0; row < page && first + row < b->archive_count; ++row) {
            const IzArchiveExcluded *excluded;
            const Entry *entry = archive_entry(b, first + row, &excluded);
            const int y = 250 + (int)row * 91;
            const bool selected = first + row == b->archive_cursor;
            const unsigned bg = selected ? CARD : PANEL;
            rounded_panel(100, y, 1720, 83, 12, bg, bg);
            text(122, y + 6, entry->title[0] ? entry->title : entry->name, selected ? TEXT : MUTED, bg, BODY_TEXT, 1100);
            if (b->content_catalog) {
                text(122, y + 39, ui_label(entry->switch1 ? "Mods and game update" : entry->nup ? "Add-on content" : "RomFS mods and code patches"), TEAL, bg, FOOTER_TEXT, 1100);
                text(1260, y + 8, entry->name, MUTED, bg, FOOTER_TEXT, 520);
                continue;
            }
            char size[32], summary[192];
            bytes_label(size, sizeof size, entry->bytes);
            const IzArchiveState state = iz_archive_inventory_state(entry);
            const char *status = excluded ?
                (excluded->reason == IZ_ARCHIVE_EXCLUDED_UPDATE ? "Update file · browse only" : "Duplicate source · browse only") :
                state == IZ_ARCHIVE_INCOMPLETE ? "Incomplete" :
                state == IZ_ARCHIVE_PREPARED ? "Prepared" : state == IZ_ARCHIVE_NEEDS_IMPORT ? "Prepare in options" : "Ready";
            char parts[32];
            if (entry->parts > 1) snprintf(parts, sizeof parts, " · %u %s", entry->parts, ui_label("parts"));
            else snprintf(parts, sizeof parts, "%s", entry->split && !entry->parts ? ui_label(" · parts unknown") : "");
            snprintf(summary, sizeof summary, "%s · %s%s · %s",
                     iz_archive_inventory_format(entry), size, parts, ui_label(status));
            text(122, y + 39, summary, excluded || state == IZ_ARCHIVE_INCOMPLETE ? GOLD : TEAL, bg, FOOTER_TEXT, 1100);
            text(1260, y + 8, entry->name, MUTED, bg, FOOTER_TEXT, 520);
            const int root = iz_archive_inventory_root(entry->name);
            if (root >= 0) text(1260, y + 39, iz_library_roots[root], TEAL, bg, FOOTER_TEXT, 520);
        }
        if (b->transfer_name[0]) {
            char transfer[380];
            if (b->transfer_status == IZ_TRANSFER_RECEIVING && b->total)
                snprintf(transfer, sizeof transfer, "%s %u%%: %s", ui_label(transfer_label(b->transfer_status)),
                         (unsigned)(100 * b->received / b->total), b->transfer_name);
            else snprintf(transfer, sizeof transfer, "%s: %s", ui_label(transfer_label(b->transfer_status)), b->transfer_name);
            text(107, 906, transfer, b->transfer_status >= IZ_TRANSFER_INVALID ? GOLD : TEAL, PANEL, FOOTER_TEXT, 1620);
        }
        if (b->archive_count) {
            char page_label[48];
            snprintf(page_label, sizeof page_label, "%zu / %zu", b->archive_cursor / page + 1, (b->archive_count + page - 1) / page);
            text(1790 - text_width(page_label, FOOTER_TEXT), 207, page_label, MUTED, PANEL, FOOTER_TEXT, 220);
        }
        return;
    }
#ifndef IZ_PREVIEW
    if (b->dialog == DIALOG_EXTERNAL_SOURCES || b->dialog == DIALOG_EXTERNAL_GAMES) {
        draw_external_library(b);
        return;
    }
    if (b->dialog == DIALOG_RETURN_SNAPSHOT) {
        draw_return_snapshot(b);
        return;
    }
    if (b->dialog == DIALOG_LAYERED_WAIT) {
        draw_layered_wait(&b->layered_work);
        return;
    }
    if (b->dialog == DIALOG_LAYERED) {
        draw_layered(b);
        return;
    }
#endif
    if (b->dialog == DIALOG_HOST_REQUIRED) {
        draw_host_required(b);
        return;
    }
    if (b->dialog == DIALOG_LAUNCH_ERROR) {
        draw_launch_error(&b->launch_error, can_retry_layered(b));
        return;
    }
    if (b->dialog == DIALOG_LANGUAGE || b->dialog == DIALOG_GLOBAL_LANGUAGE) {
        draw_language_picker(b, current);
        return;
    }
    if (b->dialog == DIALOG_GLOBAL_SETTINGS || b->dialog == DIALOG_CONFIRM_GLOBAL) {
        draw_global_settings(b);
        return;
    }
    if (b->dialog == DIALOG_OPTIONS) {
        draw_game_options(b, current);
        return;
    }
#ifndef IZ_PREVIEW
    if (b->dialog == DIALOG_STORAGE) {
        draw_storage(b);
        return;
    }
    if (b->dialog == DIALOG_SD_PARTS) {
        draw_sd_parts(b);
        return;
    }
    if (b->dialog == DIALOG_NUP_PLAY) {
        draw_nup_play(b);
        return;
    }
    if (b->dialog == DIALOG_NUP_PREPARE) {
        draw_nup_prepare(b);
        return;
    }
    if (b->dialog == DIALOG_SAVE_HISTORY) {
        draw_save_history(b);
        return;
    }
#endif
    if (b->dialog == DIALOG_DIRECT_SLOT) {
        draw_direct_slots(b);
        return;
    }
    if (b->dialog == DIALOG_SWITCH_SAVES) {
        draw_switch_saves(b);
        return;
    }
    if (b->dialog == DIALOG_DIAGNOSTICS || b->dialog == DIALOG_GAME_LOG) {
        draw_diagnostics(b, current);
        return;
    }
    if (b->dialog == DIALOG_NUP_ADDONS) {
        game_menu_page("Add-on content", display_name(current), MENU_ICON_PUZZLE);
        game_menu_row(GAME_MENU_BODY_Y, ui_label("Use bundled DLC"),
                      ui_label(b->nup_dlc_unreadable ? "Unavailable" : b->settings.dlc_enabled ? "On" : "Off"), true, false);
        text(GAME_MENU_X, GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP + GAME_MENU_SECTION_GAP,
             ui_label(b->nup_dlc_unreadable ? "Could not read the DLC setting. Check the SD card and retry." :
                      b->settings_error ? "Could not save this change. Check the SD card and retry." :
                      "Applies to DLC inside this NUP on the next Direct loader launch."),
             b->nup_dlc_unreadable || b->settings_error ? ALERT_INK : MUTED, PANEL, FOOTER_TEXT, GAME_MENU_WIDTH);
        return;
    }
    if (b->dialog == DIALOG_SWITCH_CONTENT) {
        game_menu_page("Game update", display_name(current), MENU_ICON_DOWNLOAD);
        text(GAME_MENU_X, GAME_MENU_CONTEXT_Y, "Update details", TEAL, PANEL, FOOTER_TEXT, GAME_MENU_WIDTH);
        if (b->switch_update_name[0] || b->switch_update_embedded) {
            char revision[48], size[64] = "";
            if (b->switch_update_bytes) bytes_label(size, sizeof size, b->switch_update_bytes);
            else snprintf(size, sizeof size, "%s", b->switch_update_embedded ? "Included in the XCI" : "Unavailable");
            if (b->switch_update_version) snprintf(revision, sizeof revision, "%u", b->switch_update_version);
            else strcpy(revision, "Unavailable");
            rounded_panel(GAME_MENU_X, GAME_MENU_BODY_Y, GAME_MENU_WIDTH, 120, 12, CARD, CARD);
            text(GAME_MENU_X + 20, GAME_MENU_BODY_Y + 12, "Patch version", MUTED, CARD, BODY_TEXT, GAME_MENU_WIDTH - 40);
            text(GAME_MENU_X + 20, GAME_MENU_BODY_Y + 48,
                 b->switch_update_display_version[0] ? b->switch_update_display_version : "Version unavailable",
                 TEXT, CARD, b->switch_update_display_version[0] ? TITLE_TEXT : BODY_TEXT, GAME_MENU_WIDTH - 40);
            int y = GAME_MENU_BODY_Y + 120 + GAME_MENU_SECTION_GAP;
            if (b->switch_update_toggle) {
                game_menu_icon_row(y, "Use update", b->switch_update_enabled ? "On" : "Off", true, false, MENU_ICON_DOWNLOAD);
                y += GAME_MENU_ROW_STEP;
            }
            game_menu_row(y, b->switch_update_embedded ? "Source: included in the XCI" : "Source: attached update",
                          b->switch_update_name[0] ? b->switch_update_name : "Part of the selected game image", false, false);
            y += GAME_MENU_ROW_STEP;
            game_menu_row(y, "Update size", size, false, false);
            y += GAME_MENU_ROW_STEP;
            game_menu_row(y, "Package revision", revision, false, false);
            y += GAME_MENU_ROW_STEP;
            const char *status = !b->switch_update_enabled ? "Off - base game selected" : b->switch_update_imported ? "Applied to the current import" :
                b->switch_update_version ? "Applied on the next import" : "Not verified yet";
            game_menu_row(y, "Status", status, false, false);
        } else {
            text(GAME_MENU_X, GAME_MENU_BODY_Y + 16, b->switch_update_error[0] ? "Update information unavailable." :
                 "No update found for this game.", MUTED, PANEL, BODY_TEXT, GAME_MENU_WIDTH);
        }
        if (b->switch_update_toggle) {
            text(GAME_MENU_X, 740, "Changing this selection may require another import.", MUTED, PANEL, DETAIL_TEXT, GAME_MENU_WIDTH);
            text(GAME_MENU_X, 778, "Existing prepared versions and saved progress stay on microSD.", MUTED, PANEL, DETAIL_TEXT, GAME_MENU_WIDTH);
        } else if (b->switch_update_embedded) {
            text(GAME_MENU_X, 740, "A separate base image is needed to play without this update.", MUTED, PANEL, DETAIL_TEXT, GAME_MENU_WIDTH);
        } else if (b->switch_update_name[0]) {
            text(GAME_MENU_X, 740, "The update is applied automatically for this format.", MUTED, PANEL, DETAIL_TEXT, GAME_MENU_WIDTH);
        }
        if (b->switch_update_error[0]) text(GAME_MENU_X, 840, b->switch_update_error, GOLD, PANEL, DETAIL_TEXT, GAME_MENU_WIDTH);
        return;
    }
    if (b->dialog == DIALOG_TRANSFER) { draw_transfer(b); return; }
    int height = 495;
    if (b->dialog == DIALOG_REPORTED_MEMORY) height = 615;
    if (b->dialog == DIALOG_CONFIRM_COMPATIBILITY) height = 360;
    if (b->dialog == DIALOG_SETTINGS) { draw_game_settings(b, current); return; }
    if (b->dialog == DIALOG_CONFIRM_SETTINGS) { draw_settings_confirmation(b, current); return; }
    rounded_panel(464, 251, 992, height, 24, PANEL, 0x111a2a);
    rect(524, 367, 872, 1, OUTLINE);
    if (b->dialog == DIALOG_CONFIRM_COMPATIBILITY) {
        text(524, 294, ui_label("Experimental launch?"), GOLD, PANEL, TITLE_TEXT, 808);
        draw_experiment_marker(294);
        text(524, 412, display_name(current), TEXT, PANEL, TITLE_TEXT, 872);
        text(524, 499, ui_label("The alternate runtime may close the game unexpectedly."), GOLD, PANEL, BODY_TEXT, 872);
    } else if (b->dialog == DIALOG_SAVE_BACKUP) {
        text(524, 294, "Back up saved data", TEXT, PANEL, TITLE_TEXT, 872);
        text(524, 404, display_name(current), MUTED, PANEL, BODY_TEXT, 872);
        if (b->backup_queued) {
            text(524, 488, "Copying saved data to the SD card…", TEAL, PANEL, BODY_TEXT, 872);
        } else if (b->backup_result == IZ_SAVE_BACKUP_DONE || b->backup_result == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED) {
            char path[96];
            snprintf(path, sizeof(path), "backups/%s/", b->backup_label);
            const bool confirmed = b->backup_result == IZ_SAVE_BACKUP_DONE;
            text(524, 488, confirmed ? "Backup complete" : "Backup written. SD commit failed.",
                 confirmed ? TEAL : GOLD, PANEL, BODY_TEXT, 872);
            text(524, 544, path, TEXT, PANEL, FOOTER_TEXT, 872);
            text(524, 584, confirmed ? "This folder is next to the game's save folder." :
                 "Reconnect the SD card and retry the backup.", MUTED, PANEL, FOOTER_TEXT, 872);
        } else {
            const char *message = b->backup_result == IZ_SAVE_BACKUP_EMPTY ? "This game has no saved files." :
                "Could not finish writing the backup to the SD card.";
            text(524, 488, message, ALERT_INK, PANEL, BODY_TEXT, 872);
        }
    } else if (b->dialog == DIALOG_SETTINGS) {
        draw_game_settings(b, current);
    } else if (b->dialog == DIALOG_CONFIRM_SETTINGS) {
        draw_settings_confirmation(b, current);
    } else if (b->dialog == DIALOG_DELETE) {
        text(524, 294, ui_label("Delete saved data?"), TEXT, PANEL, TITLE_TEXT, 872);
        text(524, 404, b->save_title, MUTED, PANEL, BODY_TEXT, 872);
        text(524, 460, display_name(current), TEAL, PANEL, TITLE_TEXT, 872);
        const char *warning = current->directory ? ui_label("This will delete the folder and everything in it.") :
            ui_label("This will permanently delete the selected save file.");
        text(524, 570, warning, ALERT_INK, PANEL, BODY_TEXT, 872);
    } else if (b->dialog == DIALOG_DELETE_IMAGE || b->dialog == DIALOG_DELETE_ALL_SAVES) {
        const bool image = b->dialog == DIALOG_DELETE_IMAGE;
        text(524, 294, image ? ui_label("Delete game image?") : ui_label("Delete all saved data?"), DELETE_TEXT, PANEL, TITLE_TEXT, 872);
        text(524, 412, display_name(current), TEXT, PANEL, TITLE_TEXT, 872);
        const char *warning = !image ? ui_label("All active save slots for this game will be cleared.") :
            current->loose ? ui_label("The RomFS files and their parts will be deleted.") :
            current->split || current->incomplete ? ui_label("All parts of the selected dump will be deleted.") :
            ui_label("The selected game image will be deleted.");
        text(524, 499, warning, ALERT_INK, PANEL, BODY_TEXT, 872);
    } else if (b->dialog == DIALOG_CANCEL_TRANSFER) {
        text(524, 294, ui_label("Cancel transfer?"), TEXT, PANEL, TITLE_TEXT, 872);
        text(524, 410, b->cancel_transfer_name, TEAL, PANEL, BODY_TEXT, 872);
        text(524, 488, ui_label("Partial data for this transfer will be deleted from the SD card."), ALERT_INK, PANEL, BODY_TEXT, 872);
        text(524, 548, "Send the file again to start from the beginning.", MUTED, PANEL, BODY_TEXT, 872);
    } else if (b->dialog == DIALOG_REPORTED_MEMORY) {
        char value[48];
        if (b->settings.reported_mib) snprintf(value, sizeof value, "‹     %u MiB     ›", b->settings.reported_mib);
        else snprintf(value, sizeof value, "‹     %s     ›", ui_label("Auto"));
        text(524, 294, ui_label("Game-reported memory"), TEXT, PANEL, TITLE_TEXT, 872);
        text(524, 396, display_name(current), MUTED, PANEL, BODY_TEXT, 872);
        text(524, 463, value, TEAL, PANEL, TITLE_TEXT, 872);
        text(524, 550, ui_label("Memory reported to the game in direct mode."), TEXT, PANEL, BODY_TEXT, 872);
        text(524, 606, ui_label("The host limits actual memory allocations."), MUTED, PANEL, FOOTER_TEXT, 872);
        const IzLearnedMemory *learned = &b->settings.learned;
        const char *mode = !learned->enabled ? "Off" : b->settings.reported_mib ? "Paused by manual value" : "On";
        game_menu_row(656, ui_label("Learn at startup (experimental)"), ui_label(mode), false, false);
        draw_experiment_marker(656);
        char hint[160];
        if (learned->next) snprintf(hint, sizeof hint, ui_label("Learned startup value is %u MiB."), learned->next);
        else if (learned->blocked) snprintf(hint, sizeof hint, ui_label("Using Auto after a memory refusal at %u MiB."), learned->blocked);
        else snprintf(hint, sizeof hint, "%s", ui_label("Auto can try 8992 or 9600 MiB after a repeated startup stall."));
        text(524, 742, hint, MUTED, PANEL, FOOTER_TEXT, 872);
    } else if (b->dialog == DIALOG_ROOM || b->dialog == DIALOG_EXEFS) {
        const bool edit_budget = b->dialog == DIALOG_EXEFS;
        const unsigned room = b->settings.room, budget = b->settings.exefs_budget;
        const unsigned available = room - IZ_ROOM_OVERHEAD_MIB;
        const bool fits = budget <= available;
        char amount[64], details[96];
        if (edit_budget && !budget)
            snprintf(amount, sizeof(amount), "‹     Auto     ›");
        else snprintf(amount, sizeof(amount), "‹     %u MiB     ›", edit_budget ? budget : room);
        snprintf(details, sizeof(details), "Available for ExeFS  %u MiB  ·  Loader room  %u MiB", available, room);
        text(524, 294, edit_budget ? "ExeFS budget" : "Loader room", TEXT, PANEL, TITLE_TEXT, 872);
        text(524, 396, current ? display_name(current) : "", MUTED, PANEL, BODY_TEXT, 872);
        text(524, 463, amount, fits ? TEAL : ALERT_INK, PANEL, TITLE_TEXT, 872);
        text(524, 550, details, TEXT, PANEL, BODY_TEXT, 872);
        if (!fits) {
            snprintf(details, sizeof(details), "This budget needs a Loader room of at least %u MiB.",
                     min_room_for_settings(b));
            text(524, 606, details, ALERT_INK, PANEL, BODY_TEXT, 872);
        } else if (room > b->requested_room) {
            snprintf(details, sizeof(details), "Loader room increased to %u MiB to fit this budget.", room);
            text(524, 606, details, GOLD, PANEL, BODY_TEXT, 872);
        } else if (edit_budget) {
            snprintf(details, sizeof(details), "Auto keeps the original %u MiB limit per module.", IZ_EXEFS_MIN_MIB);
            text(524, 606, details, MUTED, PANEL, BODY_TEXT, 872);
        } else {
            text(524, 606, "A larger reserve leaves less memory for the game.", MUTED, PANEL, BODY_TEXT, 872);
        }
    }
}

static const char *switch1_format(const Entry *entry) {
    const IzArchiveKind kind = iz_archive_kind(entry->name, NULL);
    if (kind == IZ_ARCHIVE_XCI) return "XCI";
    if (kind == IZ_ARCHIVE_NSP) return "NSP";
    return "NSZ";
}

static const char *entry_type(const Entry *entry) {
    if (entry->directory) return "Folder";
    if (entry->switch1) return switch1_format(entry);
    if (entry->archive) return switch1_format(entry);
    if (entry->layered_only) return iz_usb_sd_romfs_path(entry->name) ? "RomFS" : "LayeredFS";
    if (entry->loose) return entry->needs_exefs ? "RomFS" : "ExeFS + RomFS";
    if (entry->incomplete) return "Incomplete NUP";
    if (entry->nup) return entry->split ? "Split NUP" : "NUP";
    return "File";
}

static void draw_notice(const Browser *b) {
    card(1285, 781, 541, 143, ALERT_BG);
    text(1302, 796, "Status", ALERT_INK, ALERT_BG, 1, 490);
    const char *position = b->notice;
    for (int line = 0; line < 3 && *position; ++line) {
        size_t n = strlen(position);
        if (n > 34) {
            n = 34;
            while (n > 16 && position[n] != ' ') --n;
        }
        char segment[35];
        memcpy(segment, position, n);
        segment[n] = 0;
        text(1302, 830 + 26 * line, segment, TEXT, ALERT_BG, 1, 490);
        position += n;
        while (*position == ' ') ++position;
    }
}

static unsigned tile_color(const Entry *entry) {
    static const unsigned colors[] = {0x405570, 0x4d426e, 0x326169, 0x59455e, 0x39526c};
    uint64_t seed = entry->title_id;
    if (!seed)
        for (const unsigned char *p = (const unsigned char *)entry->name; *p; ++p)
            seed = seed * 31 + *p;
    return colors[seed % (sizeof(colors) / sizeof(*colors))];
}

static void draw_tile_badge(int x, int y, const char *label, int width, unsigned ink, unsigned background) {
    const int label_width = text_width(label, FOOTER_TEXT);
    rounded_panel(x, y, width, 35, 17, background, background);
    text(x + (width - label_width) / 2, y + 3, label, ink, background, FOOTER_TEXT, label_width + 2);
}

static void draw_tile_badges(const Entry *entry, int x, int y) {
    enum { INSET = 15, PLATFORM_WIDTH = 124, FORMAT_WIDTH = 100 };
    const unsigned prefix = (unsigned)(entry->title_id >> 56);
    const bool switch2 = game_is_switch2(entry);
    const bool switch1 = !switch2 && (entry->switch1 || prefix == 1);
    const char *platform = switch2 ? "Switch 2" : switch1 ? "Switch 1" : "Unknown";
    const char *format = entry->switch1 ? switch1_format(entry) : entry->nup ? "NUP" :
        entry->archive ? entry_type(entry) :
        entry->layered_only && !iz_usb_sd_romfs_path(entry->name) ? "LFS" : "RomFS";
    draw_tile_badge(x + INSET, y, platform, PLATFORM_WIDTH,
                    switch2 ? SWITCH2_INK : switch1 ? SWITCH1_INK : MUTED,
                    switch2 ? SWITCH2_BG : switch1 ? SWITCH1_BG : FORMAT_BG);
    draw_tile_badge(x + TILE_WIDTH - INSET - FORMAT_WIDTH, y, format, FORMAT_WIDTH,
                    entry->needs_exefs || entry->incomplete ? GOLD : TEAL, FORMAT_BG);
}

static const char *game_readiness(const Entry *entry) {
    if (entry->incomplete || (entry->needs_exefs && !entry->switch1)) return "Incomplete";
    if (entry->archive && !entry->layered_prepared) return "Import needed";
    if (entry->switch1) {
        if (entry->needs_exefs) return "Import needed";
        if (!entry->layered_prepared) return "Prepare files";
    }
    return "Ready";
}

static void draw_tile(const Browser *b, const Entry *entry, int x, int y, bool active) {
    const bool blocked = host_blocks_game(b, entry);
    const int edge = active ? 3 : 1;
    const unsigned outer = active ? (blocked ? GOLD : TEAL) : OUTLINE;
    rounded_panel(x, y, TILE_WIDTH, TILE_HEIGHT, 21, outer, outer);
    rounded_panel(x + edge, y + edge, TILE_WIDTH - 2 * edge, TILE_HEIGHT - 2 * edge,
                  21 - edge, tile_color(entry), 0x141b2e);
    draw_tile_badges(entry, x, y + 16);
    artwork(b, entry, x + 13, y + TILE_ART_Y, TILE_WIDTH - 26, TILE_ART_HEIGHT);
    rect(x + 16, y + 326, TILE_WIDTH - 32, 1, outer);
    wrapped_title(x + 15, y + 341, display_name(entry), BODY_TEXT, TILE_WIDTH - 30);
    if (!entry->directory) {
        char size[40];
        bytes_label(size, sizeof(size), entry->bytes);
        if (blocked) {
            rounded_panel(x + 14, y + 398, TILE_WIDTH - 28, 33, 9, HOST_WARNING_BG, HOST_WARNING_BG);
            rounded_panel(x + 27, y + 404, 13, 12, 6, GOLD, GOLD);
            rounded_panel(x + 30, y + 407, 7, 9, 3, HOST_WARNING_BG, HOST_WARNING_BG);
            rounded_panel(x + 24, y + 412, 19, 13, 3, GOLD, GOLD);
            text(x + 54, y + 400, "Switch 2 only", GOLD, HOST_WARNING_BG, FOOTER_TEXT, TILE_WIDTH - 74);
        } else {
            const char *status = game_readiness(entry);
            text(x + 15, y + 402, status, strcmp(status, "Ready") ? GOLD : TEAL, CARD, FOOTER_TEXT, TILE_WIDTH - 30);
        }
        text(x + 15, y + 437, size, MUTED, CARD, FOOTER_TEXT, TILE_WIDTH - 30);
    }
}

static void draw_grid_tile(Browser *b, size_t index, int x, int y, unsigned *remaining) {
    const Entry *entry = &b->items[index];
    const bool active = index == b->selected;
    if (!b->tiles) {
        draw_tile(b, entry, x, y, active);
        return;
    }
    const size_t slot = index % GAME_PAGE;
    TileKey *key = &b->tiles->keys[slot];
    const CoverSlot *image = find_cover(b, entry);
    const uint64_t revision = image && image->image.pixels ? image->revision : 0;
    const bool blocked = host_blocks_game(b, entry);
    if (!key->valid || key->active != active || key->blocked != blocked || key->russian != ui_russian ||
        key->cover_revision != revision || memcmp(&key->entry, entry, sizeof *entry)) {
        // Bound cold work when a scan replaces the page or several covers arrive.
        // Narrow strips about to scroll offscreen can use the clipped renderer.
        const int shown_top = y < clip_top ? clip_top : y;
        const int shown_bottom = y + TILE_HEIGHT > clip_bottom ? clip_bottom : y + TILE_HEIGHT;
        if (!*remaining || shown_bottom - shown_top < TILE_HEIGHT / 4) {
            draw_tile(b, entry, x, y, active);
            return;
        }
        --*remaining;
        uint32_t *output = pixels;
        const int top = clip_top, bottom = clip_bottom;
        pixels = &b->tiles->samples[slot][0][0];
        pixel_width = TILE_WIDTH;
        clip_top = 0;
        clip_bottom = TILE_HEIGHT;
        draw_tile(b, entry, 0, 0, active);
        pixels = output;
        pixel_width = WIDTH;
        clip_top = top;
        clip_bottom = bottom;
        memcpy(&key->entry, entry, sizeof *entry);
        key->cover_revision = revision;
        key->active = active;
        key->blocked = blocked;
        key->russian = ui_russian;
        key->valid = true;
    }
    const int first = y < clip_top ? clip_top - y : 0;
    const int end = y + TILE_HEIGHT > clip_bottom ? clip_bottom - y : TILE_HEIGHT;
    for (int row = first; row < end; ++row) {
        const int inset = round_inset(row, TILE_HEIGHT, 21);
        memcpy(pixels + (row + y) * WIDTH + x + inset, &b->tiles->samples[slot][row][inset],
               (TILE_WIDTH - 2 * inset) * sizeof(*pixels));
    }
}

static size_t grid_max(const Browser *b) {
    const size_t rows = game_rows(b->count);
    const size_t height = rows ? rows * TILE_STRIDE - TILE_Y_GAP : 0;
    return height > GRID_BOTTOM - GRID_Y ? height - (GRID_BOTTOM - GRID_Y) : 0;
}

static void draw_game_grid(Browser *b) {
    if (!b->tried_tiles) {
        b->tried_tiles = true;
        b->tiles = malloc(sizeof *b->tiles);
        if (b->tiles) memset(b->tiles->keys, 0, sizeof b->tiles->keys);
    }
    const size_t pos = (size_t)(b->scroll + 0.5), first_row = pos / TILE_STRIDE;
    int y = GRID_Y - (int)(pos % TILE_STRIDE);
    clip_top = GRID_Y;
    clip_bottom = GRID_BOTTOM;
    unsigned remaining = 2;
    for (size_t row = first_row; y < GRID_BOTTOM && row < game_rows(b->count); ++row, y += TILE_STRIDE) {
        for (size_t col = 0; col < GAME_COLUMNS; ++col) {
            const size_t i = row * GAME_COLUMNS + col;
            if (i >= b->count) break;
            draw_grid_tile(b, i, GRID_X + (int)col * (TILE_WIDTH + TILE_X_GAP), y, &remaining);
        }
    }
    clip_top = 0;
    clip_bottom = HEIGHT;
    const size_t max = grid_max(b);
    if (!max) return;
    const int track = GRID_BOTTOM - GRID_Y;
    const int proportional = (int)((size_t)track * (size_t)track / (max + (size_t)track));
    const int thumb = proportional < 38 ? 38 : proportional;
    const int top = (int)((double)(track - thumb) * b->scroll / (double)max);
    rounded_panel(1220, GRID_Y, 6, track, 3, OUTLINE, OUTLINE);
    rounded_panel(1220, GRID_Y + top, 6, thumb, 3, TEAL, TEAL);
}

static void draw_file_columns(void) {
    text(99, 220, "Name", MUTED, PANEL, FOOTER_TEXT, 250);
    text(876, 220, "Type", MUTED, PANEL, FOOTER_TEXT, 155);
    text(1138, 220, "Size", MUTED, PANEL, FOOTER_TEXT, 70);
    rect(87, 257, 1124, 1, OUTLINE);
}

static void draw_file_row(unsigned row, const char *name, const char *type, uint64_t bytes,
                          bool directory, bool active, unsigned type_ink, unsigned icon_ink) {
    const int y = 263 + GAME_MENU_ROW_STEP * (int)row;
    const unsigned background = active ? ACTIVE_CARD : row % 2 ? 0x172136 : 0x131d30;
    rounded_panel(87, y, 1124, GAME_MENU_ROW_HEIGHT, 10, background, background);
    if (active) rect(87, y + 8, 4, 40, TEAL);
    if (directory) folder(105, y + 12, GOLD);
    else package_icon(107, y + 10, icon_ink, background);
    text(157, y + 15, name, TEXT, background, BODY_TEXT, 690);
    text(876, y + 16, type, type_ink, background, DETAIL_TEXT, 165);
    if (!directory) {
        char size[40];
        bytes_label(size, sizeof size, bytes);
        const int width = text_width(size, DETAIL_TEXT);
        text(1190 - width, y + 16, size, active ? TEAL : MUTED, background, DETAIL_TEXT, width + 2);
    }
}

static void draw_file_list(const Browser *b, size_t end) {
    draw_file_columns();
    for (size_t i = b->first; i < end; ++i) {
        const Entry *entry = &b->items[i];
        const bool blocked = b->view == VIEW_FILES && host_blocks_game(b, entry);
        draw_file_row(i - b->first, entry->name, entry_type(entry), entry->bytes, entry->directory, i == b->selected,
                      blocked || entry->incomplete ? GOLD : MUTED, entry->nup ? TEAL : MUTED);
    }
}

static const char *card_time_text(IzCardTime value, const char *empty, char date[32]) {
    if (value.state == IZ_CARD_TIME_NONE) return "";
    if (value.state == IZ_CARD_TIME_FOUND) {
        struct tm utc;
        return gmtime_r(&value.when, &utc) && strftime(date, 32, "%Y-%m-%d %H:%M UTC", &utc) ?
            date : "Unavailable";
    }
    if (value.state == IZ_CARD_TIME_READING) return "Reading…";
    if (value.state == IZ_CARD_TIME_EMPTY) return empty;
    if (value.state == IZ_CARD_TIME_UNCONFIRMED) return "Unconfirmed";
    return "Unavailable";
}

static void draw_card_time(int y, const char *label, IzCardTime value, const char *empty) {
    char date[32], line[144];
    const char *detail = card_time_text(value, empty, date);
    if (!detail[0]) return;
    snprintf(line, sizeof line, "%s  %s", ui_label(label), detail == date ? date : ui_label(detail));
    text(1289, y, line, MUTED, PANEL, FOOTER_TEXT, 537);
}

static void card_version(const Entry *game, char *out, size_t room) {
    if (game->display_version[0]) snprintf(out, room, "Version %s", game->display_version);
    else if (game->package_version) snprintf(out, room, "NUP v%u", game->package_version);
    else *out = 0;
}

static const char *card_source(const Entry *game) {
    if (game->incomplete) return "Check the transfer and split parts";
    if (game->needs_exefs) return game->switch1 ? "First launch imports the game" : "Original ExeFS is missing";
    if (game->switch1 && !game->layered_prepared) return "LayeredFS files need preparation";
    return game->name;
}

// The browser's two opaque panels occupy most of the framebuffer. Paint each
// horizontal span once, including the gaps outside their rounded corners.
static void draw_background(bool panels) {
    enum { LIST_X = 64, LIST_END = 1236, DETAIL_X = 1260, DETAIL_END = 1856,
           PANEL_Y = 139, PANEL_H = 805, PANEL_RADIUS = 20 };
    for (int y = 0; y < HEIGHT; ++y) {
        const unsigned bg = blend_color(0x151e30, BG, y * 255u / (HEIGHT - 1));
        const int row = y - PANEL_Y;
        if (!panels || row < 0 || row >= PANEL_H) {
            rect(0, y, WIDTH, 1, bg);
            continue;
        }
        const int inset = round_inset(row, PANEL_H, PANEL_RADIUS);
        const unsigned t = row * 255u / (PANEL_H - 1);
        rect(0, y, LIST_X + inset, 1, bg);
        rect(LIST_X + inset, y, LIST_END - LIST_X - 2 * inset, 1, blend_color(PANEL, 0x111a2a, t));
        rect(LIST_END - inset, y, DETAIL_X - LIST_END + 2 * inset, 1, bg);
        rect(DETAIL_X + inset, y, DETAIL_END - DETAIL_X - 2 * inset, 1, blend_color(0x1b2940, 0x131c2d, t));
        rect(DETAIL_END - inset, y, WIDTH - DETAIL_END + inset, 1, bg);
    }
}

static void draw_shortcut_title(const Cover *icon, const char *title, const char *stage) {
    draw_background(false);
    if (icon->pixels) {
        rounded_panel(904, 388, 112, 112, 14, PANEL, 0x111a2a);
        cover_pixels(912, 396, 96, 96, icon);
    } else package_icon(943, 438, TEAL, BG);
    int width = text_width(title, TITLE_TEXT);
    if (width > 1540) width = 1540;
    text((WIDTH - width) / 2, 532, title, TEXT, BG, TITLE_TEXT, width);
    width = text_width(stage, BODY_TEXT);
    text((WIDTH - width) / 2, 615, stage, TEAL, BG, BODY_TEXT, width);
}

// Return the logo for the compact framebuffer only when this scene shows it.
static const Cover *draw(Browser *b) {
#ifndef IZ_PREVIEW
    const bool usb_files = b->dialog == DIALOG_EXTERNAL_GAMES && b->external.file_path[0] &&
        !b->external.review && !b->external.delete_confirmation &&
        (!b->external.job || !b->external.job->copy_name[0]);
    if (!usb_files)
#endif
    draw_background(b->dialog == DIALOG_NONE);
    const Entry *current = b->count ? &b->items[b->selected] : NULL;
    if (b->options_game.name[0] &&
        (b->dialog == DIALOG_OPTIONS || (b->dialog >= DIALOG_SETTINGS && b->dialog <= DIALOG_CONFIRM_SETTINGS) ||
         b->dialog == DIALOG_SWITCH_CONTENT || b->dialog == DIALOG_NUP_ADDONS || b->dialog == DIALOG_DIAGNOSTICS || b->dialog == DIALOG_GAME_LOG ||
         b->dialog == DIALOG_DELETE_IMAGE || b->dialog == DIALOG_DELETE_ALL_SAVES ||
         b->dialog == DIALOG_CONFIRM_COMPATIBILITY || b->dialog == DIALOG_SAVE_BACKUP))
        current = &b->options_game;
    if (b->dialog != DIALOG_NONE) {
        draw_dialog(b, current);
        draw_footer(b);
        return NULL;
    }

    if (!b->brand.pixels) package_icon(79, 59, TEAL, PANEL);
    else if (b->brand.width == BRAND_SIZE)
        cover_pixels(BRAND_X, BRAND_Y, BRAND_SIZE, BRAND_SIZE, &b->brand);
    text(149, 51, IZ_NUP_TITLE, TEXT, BG, TITLE_TEXT, 650);
    text(169 + text_width(IZ_NUP_TITLE, TITLE_TEXT), 68, IZ_NUP_VERSION, MUTED, BG, FOOTER_TEXT, 120);
    const bool switch1_host = b->host_platform == IZ_HOST_SWITCH1;
    const char *view_title = b->view == VIEW_SAVES ? "SAVED DATA" : b->view == VIEW_FILES ? "FILES" :
        switch1_host ? "SWITCH 1 HOST" : b->host_platform == IZ_HOST_SWITCH2 ? "SWITCH 2 HOST" : "GAME LIBRARY";
    view_title = ui_label(view_title);
    const int view_width = text_width(view_title, BODY_TEXT);
    text(1856 - view_width, 68, view_title, b->view == VIEW_LIBRARY && switch1_host ? GOLD : TEAL,
         BG, BODY_TEXT, view_width + 2);
    if (b->recovery_retry && b->view == VIEW_LIBRARY) {
        const char *label = "Donor recovery pending";
        const int warning = text_width(label, FOOTER_TEXT);
        const int key = keycap_width("ZL");
        const int action = text_width("Diagnostics", FOOTER_TEXT);
        const int width = 24 + warning + 24 + key + 12 + action + 24;
        const int left = (WIDTH - width) / 2, key_x = left + 24 + warning + 24;
        rounded_panel(left, 54, width, 54, 16, HOST_WARNING_BG, HOST_WARNING_BG);
        text(left + 24, 67, label, GOLD, HOST_WARNING_BG, FOOTER_TEXT, warning + 2);
        rounded_panel(key_x, 63, key, 36, 18, CONTROL, CONTROL);
        text(key_x + (key - text_width("ZL", BODY_TEXT)) / 2, 65, "ZL", TEXT, CONTROL, BODY_TEXT, key);
        text(key_x + key + 12, 67, "Diagnostics", TEXT, HOST_WARNING_BG, FOOTER_TEXT, action + 2);
    }

    char count[58];
    const bool library = b->view == VIEW_LIBRARY;
    if (library && b->scanning && b->count) snprintf(count, sizeof(count), "%zu games  /  Refreshing...", b->count);
    else snprintf(count, sizeof(count), b->scanning ? "%zu found  /  Scanning..." :
        library ? "%zu games" : "%zu entries", library && b->scanning ? b->scan_count : b->count);
    if (library) {
        text(88, 166, count, MUTED, PANEL, FOOTER_TEXT, 650);
    }
    else {
        const int count_width = text_width(count, FOOTER_TEXT);
        text(88, 166, view_path(b), TEXT, PANEL, BODY_TEXT, 1095 - count_width);
        text(1209 - count_width, 166, count, MUTED, PANEL, FOOTER_TEXT, count_width + 3);
    }
    rect(87, 203, 1124, 1, OUTLINE);
    if (!b->count) {
        const char *empty = library ? "No complete game dumps found." :
            b->view == VIEW_SAVES ? "No saved data here." : "No matching files.";
        text(88, 249, b->scanning ? "Searching the SD card..." : empty, MUTED, PANEL, BODY_TEXT, 1010);
    } else {
        const size_t page_rows = page_size(b), page_end = b->first + page_rows;
        const size_t end = b->count < page_end ? b->count : page_end;
        if (library) draw_game_grid(b);
        else {
            draw_file_list(b, end);
            char page[48];
            snprintf(page, sizeof(page), "%zu / %zu", b->first / page_rows + 1,
                     (b->count + page_rows - 1) / page_rows);
            text(1209 - text_width(page, FOOTER_TEXT), 884, page, MUTED, PANEL, FOOTER_TEXT, 112);
        }
    }

    const bool game_card = library && current;
    artwork(b, current, 1284, 164, 548, game_card ? 299 : 454);
    if (b->view == VIEW_SAVES)
        text(1289, 744, b->save_title, MUTED, PANEL, FOOTER_TEXT, 540);
    if (current) {
        wrapped_title(1287, game_card ? 478 : 641, display_name(current), TITLE_TEXT, 539);
        const bool warning = current->needs_exefs || current->incomplete;
        text(1289, game_card ? 600 : 776, entry_type(current), warning ? GOLD : TEAL, PANEL, BODY_TEXT, 250);
        if (!current->directory) {
            char size[40];
            bytes_label(size, sizeof(size), current->bytes);
            text(1830 - text_width(size, 1), game_card ? 600 : 776, size, MUTED, PANEL, BODY_TEXT, 160);
        }
        if (current->title_id) {
            char id[32];
            snprintf(id, sizeof(id), "%016llX", (unsigned long long)current->title_id);
            text(1289, game_card ? 638 : 828, id, MUTED, PANEL, FOOTER_TEXT, 295);
        }
        if (current->display_version[0] || current->package_version) {
            char version[36];
            card_version(current, version, sizeof version);
            const int width = text_width(version, FOOTER_TEXT) + 2;
            const int shown = width < 240 ? width : 240;
            text(1830 - shown, game_card ? 638 : 828, version, MUTED, PANEL, FOOTER_TEXT, shown);
        }
        if (game_card) {
            const IzGameCardDetails *info = &b->card_details;
            text(1289, 676, b->card_ready ? info->route : "Reading save and mod settings…", TEAL, PANEL, FOOTER_TEXT, 537);
            if (b->card_ready) {
                text(1289, 705, info->accounts, MUTED, PANEL, FOOTER_TEXT, 537);
                text(1289, 734, info->mods, TEXT, PANEL, FOOTER_TEXT, 537);
                text(1289, 763, info->profile, MUTED, PANEL, FOOTER_TEXT, 537);
                draw_card_time(792, "Slot files updated", info->times.modified, "No saved files");
                draw_card_time(821, "Verified snapshot", info->times.snapshot, "None");
            }
        }
        const char *detail = card_source(current);
        if (b->view != VIEW_SAVES && host_blocks_game(b, current)) {
            rounded_panel(1284, 866, 548, 52, 11, HOST_WARNING_BG, HOST_WARNING_BG);
            text(1300, 879, "Switch 2 host required", GOLD, HOST_WARNING_BG, BODY_TEXT, 516);
        } else if (game_card && b->card_ready && b->card_details.direct && quick_layered_game(b, current)) {
            text(1289, 858, "ZL   Try LayeredFS", TEAL, PANEL, BODY_TEXT, 537);
            text(1289, 894, "Once only  /  Separate save slot", MUTED, PANEL, FOOTER_TEXT, 537);
        } else text(1289, 874, detail, warning ? GOLD : MUTED, PANEL, BODY_TEXT, 537);
    }
    if (b->notice[0]) draw_notice(b);
    draw_footer(b);
    return &b->brand;
}

#ifndef IZ_PREVIEW
static int entry_order(const void *a, const void *b) {
    const Entry *x = a, *y = b;
    if (x->directory != y->directory) return x->directory ? -1 : 1;
    const int order = strcasecmp(display_name(x), display_name(y));
    if (order) return order;
    const int path = strcasecmp(x->name, y->name);
    return path ? path : strcmp(x->name, y->name);
}

static void notice(Browser *b, const char *message) {
    snprintf(b->notice, sizeof(b->notice), "%s", message ? message : "");
}

static bool join_path(char dst[512], const char *path, const char *name) {
    const size_t n = strlen(path);
    const int length = snprintf(dst, 512, "%s%s%s", path, n && path[n - 1] == '/' ? "" : "/", name);
    return length > 0 && length < 512;
}

static void read_game_text(const char *folder, const char *filename, char *text, size_t capacity) {
    char path[544];
    const int length = snprintf(path, sizeof(path), "%s/%s", folder, filename);
    if (length < 0 || (size_t)length >= sizeof(path)) return;
    FILE *file = fopen(path, "rb");
    if (!file) return;
    const size_t bytes = fread(text, 1, capacity - 1, file);
    fclose(file);
    size_t count = 0;
    while (count < bytes && (unsigned char)text[count] >= 32 && text[count] != 127) ++count;
    text[count] = 0;
}

static const char *const loose_art[] = {"/cover.png", "/cover.jpg", "/icon.jpg", "/icon.png", NULL};
static const char *const nup_art[] = {".png", ".jpg", NULL};

static uint64_t hash_bytes(uint64_t hash, const void *value, size_t size) {
    const unsigned char *bytes = value;
    for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    return hash;
}

static uint64_t source_key(FsFileSystem *sd, const char *path, uint64_t bytes) {
    FsTimeStampRaw stamp;
    if (R_FAILED(fsFsGetFileTimeStampRaw(sd, path + 5, &stamp)) || !stamp.is_valid) return 0;
    const uint64_t identity[] = {bytes, stamp.created, stamp.modified};
    const uint64_t key = hash_bytes(UINT64_C(14695981039346656037), identity, sizeof(identity));
    return key ? key : 1;
}

static void set_art_key(Entry *entry, const char *source, bool folder) {
    uint64_t key = hash_bytes(UINT64_C(14695981039346656037), entry->name, strlen(entry->name));
    if (entry->cover_size) {
        const uint64_t stamp[] = {entry->source_key, entry->bytes, entry->cover_offset, entry->cover_size};
        key = hash_bytes(key, stamp, sizeof(stamp));
        entry->art_key = key ? key : 1;
        return;
    }
    entry->art_key = 0;
    const char *const *names = folder ? loose_art : nup_art;
    for (size_t i = 0; names[i]; ++i) {
        char path[544];
        snprintf(path, sizeof(path), "%s%s", source, names[i]);
        struct stat st;
        if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > COVER_BYTES_LIMIT) continue;
        const uint64_t stamp[] = {i, (uint64_t)st.st_size, (uint64_t)st.st_mtime};
        key = hash_bytes(key, stamp, sizeof(stamp));
        entry->art_key = key ? key : 1;
    }
}

static void set_archive_art_key(Entry *entry, FsFileSystem *sd, const char *source, uint64_t part_stamp) {
    const uint64_t imported_art = entry->art_key;
    set_art_key(entry, source, false);
    char logical[512];
    size_t length;
    if (!entry->art_key && iz_archive_kind(source, &length) && source[length] && length < sizeof logical) {
        memcpy(logical, source, length);
        logical[length] = 0;
        set_art_key(entry, logical, false);
    }
    char update[512];
    uint64_t update_bytes = 0, update_key = 0;
    iz_switch1_update_file(source, update, &update_bytes, &update_key);
    const uint64_t stamp[] = {entry->bytes, part_stamp ? part_stamp : source_key(sd, source, entry->bytes), update_bytes,
        update_key, imported_art, entry->art_key};
    const uint64_t name_key = hash_bytes(UINT64_C(14695981039346656037), entry->name, strlen(entry->name));
    const uint64_t key = hash_bytes(name_key, stamp, sizeof stamp);
    entry->art_key = key ? key : 1;
}

static bool read_art_files(const char *source, const char *const *names, Cover *cover) {
    for (size_t i = 0; names[i]; ++i) {
        char path[544];
        snprintf(path, sizeof(path), "%s%s", source, names[i]);
        if (cover_read_file(cover, path)) return true;
    }
    return false;
}

#ifndef IZ_PREVIEW
static bool read_installed_cover(uint64_t title, Cover *cover) {
    if (!title) return false;
    const size_t capacity = sizeof(NacpStruct) + (4u << 20);
    NsApplicationControlData *data = malloc(capacity);
    if (!data) return false;
    bool loaded = false;
    if (R_SUCCEEDED(nsInitialize())) {
        const NsApplicationControlSource source = NsApplicationControlSource_Storage;
        const size_t offset = sizeof data->nacp;
        uint64_t size = 0;
        uint32_t unused = 0;
        Result rc = nsGetApplicationControlData2(source, title, data, capacity, 0, 1, &size, &unused);
        if (R_FAILED(rc) || size <= offset)
            rc = nsGetApplicationControlData2(source, title, data, capacity, 0, 0, &size, &unused);
        if (R_FAILED(rc) || size <= offset)
            rc = nsGetApplicationControlData(source, title, data, capacity, &size);
        if (R_SUCCEEDED(rc) && size > offset && size <= capacity)
            loaded = cover_decode(cover, (const unsigned char *)data + offset, size - offset);
        nsExit();
    }
    free(data);
    return loaded;
}
#endif

static bool read_game_cover(const char *keys, const Entry *entry, const char *source, Cover *cover) {
#ifndef IZ_PREVIEW
    char imported[512];
    if (entry->switch1) {
        uint64_t title;
        if (iz_switch1_import(source, imported, &title) && read_art_files(imported, loose_art, cover)) return true;
    }
#endif
    if (entry->cover_size && entry->cover_size <= COVER_BYTES_LIMIT) {
        void *data = malloc(entry->cover_size);
        const bool loaded = data &&
            iz_read_nup_cover(source, entry->cover_offset, data, entry->cover_size) &&
            cover_decode(cover, data, entry->cover_size);
        free(data);
        if (loaded) return true;
    }
    if (read_art_files(source, entry->loose ? loose_art : nup_art, cover)) return true;
#ifndef IZ_PREVIEW
    uint64_t title = entry->title_id;
    if (entry->switch1 || entry->archive) {
        char logical[512];
        size_t length;
        if (iz_archive_kind(source, &length) && source[length] && length < sizeof logical) {
            memcpy(logical, source, length);
            logical[length] = 0;
            if (read_art_files(logical, nup_art, cover)) return true;
        }
        IzSwitchArchivePreview info;
        const bool loaded = iz_switch1_archive_preview(source, keys, true, &info) &&
            info.icon && info.icon_size <= COVER_BYTES_LIMIT && cover_decode(cover, info.icon, info.icon_size);
        if (info.title) title = info.title;
        free(info.icon);
        if (loaded) return true;
    }
    return read_installed_cover(title, cover);
#else
    (void)keys;
    return false;
#endif
}

static bool has_cover_source(const Entry *entry) {
    return entry->nup || entry->loose || entry->switch1 || entry->archive;
}

#ifndef IZ_PREVIEW
#include "shortcut_browser.inc"
#endif

#include "cover_worker.inc"

typedef struct PendingFolder {
    struct PendingFolder *next;
    char path[512];
} PendingFolder;

typedef struct LibraryScanWork LibraryScanWork;
static bool approve_scan_publication(LibraryScanWork *work);
static bool scan_was_canceled(LibraryScanWork *work);
static void publish_file_rows(LibraryScanWork *work, const Browser *files);
static void invalidate_library_scan(LibraryScanWork *work);
static void stop_library_scan(Browser *b, LibraryScanWork *work);
static bool poll_library_scan(Browser *b, LibraryScanWork *work);

typedef struct {
    LibraryScanWork *coordinator;  // on the browser cursor
    LibraryScanWork *job;          // on the private discovery cursor
    PendingFolder *todo;
    // Keep the displayed library while browsing folders. Back should not have
    // to reopen the on-card index before it can show the previous selection.
    Entry *parked_library;
    size_t parked_count, parked_capacity, parked_selection;
    double parked_scroll;
    bool library_parked;
    Entry *games;
    size_t game_capacity;
    FsFileSystem *sd;
    FsDir dir;
    FsDirectoryEntry rows[16];
    char path[512], problem[640], rejected[4096];
    size_t rejects, rejected_bytes, rejects_shown;
    s64 next, count;
    bool open, checked_romfs, incomplete, no_memory;
} Scan;

static void scan_problem(Scan *scan, const char *path, const char *operation, unsigned error) {
    if (scan->incomplete) return;
    scan->incomplete = true;
    snprintf(scan->problem, sizeof(scan->problem), "%s %s (0x%x)", operation, path, error);
}

static void scan_reject(Scan *scan, const char *path, const char *reason) {
    ++scan->rejects;
    const size_t room = sizeof scan->rejected - scan->rejected_bytes;
    const int n = snprintf(scan->rejected + scan->rejected_bytes, room, "Skipped %s: %s\n", path, reason);
    if (n > 0 && (size_t)n < room) {
        scan->rejected_bytes += (size_t)n;
        ++scan->rejects_shown;
    } else scan->rejected[scan->rejected_bytes] = 0;
}

static Entry *new_entry(Browser *b, Scan *scan) {
    const bool library = b->view == VIEW_LIBRARY;
    Entry **items = library ? &scan->games : &b->items;
    size_t *capacity = library ? &scan->game_capacity : &b->capacity;
    size_t *count = library ? &b->scan_count : &b->count;
    if (*count == *capacity) {
        const size_t max = SIZE_MAX / sizeof(**items);
        const size_t grown = !*capacity ? 32 : *capacity > max / 2 ? max : *capacity * 2;
        Entry *expanded = grown > *capacity ? realloc(*items, grown * sizeof(*expanded)) : NULL;
        if (!expanded) {
            scan->no_memory = true;
            return NULL;
        }
        *items = expanded;
        *capacity = grown;
    }
    return &(*items)[(*count)++];
}

static void scan_stop(Scan *scan) {
    if (scan->open) fsDirClose(&scan->dir);
    scan->open = false;
    while (scan->todo) {
        PendingFolder *folder = scan->todo;
        scan->todo = folder->next;
        free(folder);
    }
    free(scan->games);
    scan->games = NULL;
    scan->game_capacity = 0;
}

static bool scan_queue(Scan *scan, const char *path) {
    PendingFolder *folder = malloc(sizeof(*folder));
    if (!folder) return false;
    strcpy(folder->path, path);
    folder->next = scan->todo;
    scan->todo = folder;
    return true;
}

static void scan_open_roots(Browser *b, Scan *scan) {
    scan->incomplete = false;
    scan->problem[0] = 0;
    scan->rejected[0] = 0;
    scan->rejects = scan->rejected_bytes = scan->rejects_shown = 0;
    scan->no_memory = false;
    scan->sd = fsdevGetDeviceFileSystem("sdmc");
    if (scan->sd && b->view == VIEW_SAVES) {
        struct stat status;
        if (stat(b->save_path, &status) && errno == ENOENT) {
            b->scanning = false;
            return;
        }
    }
    b->scanning = scan->sd != NULL;
    if (b->scanning && b->view == VIEW_LIBRARY) {
        for (size_t i = 0; iz_library_roots[i]; ++i) {
            if (scan_was_canceled(scan->job)) return;
            char path[512];
            if (!join_path(path, sd_root, iz_library_roots[i])) continue;
            struct stat status;
            if (stat(path, &status)) {
                if (errno != ENOENT) scan_problem(scan, path, "stat", (unsigned)errno);
            } else if (S_ISDIR(status.st_mode) && !scan_queue(scan, path)) scan->no_memory = true;
        }
    } else if (b->scanning) b->scanning = scan_queue(scan, view_path(b));
    if (!b->scanning) notice(b, "Could not start SD scan.");
}

static void scan_begin(Browser *b, Scan *scan) {
    if (b->view == VIEW_LIBRARY) b->library_scan_complete = false;
    invalidate_library_scan(scan->coordinator);
    ++b->cover_worker.epoch;
    b->card.wanted = false;
    b->card.recent_count = b->card.next_recent = 0;
    b->card_ready = false;
    ++b->card.generation;
    scan_stop(scan);
    b->scan_count = 0;
    if (b->view == VIEW_LIBRARY) {
        for (size_t i = 0; i < sizeof b->covers / sizeof *b->covers; ++i)
            if (!b->covers[i].image.pixels) b->covers[i].used = false;
    }
    if (b->view != VIEW_LIBRARY && b->dialog != DIALOG_ARCHIVES) {
        clear_covers(b);
        b->count = b->selected = b->first = 0;
    }
    b->scanning = true;
}

static void select_entry(Browser *b, size_t index) {
    b->selected = index;
    const size_t step = b->view == VIEW_LIBRARY ? GAME_COLUMNS : FILE_PAGE;
    b->first = index / step * step;
}

static const Entry *find_game(const Entry *entries, size_t count, const char *path) {
    for (size_t i = 0; i < count; ++i)
        if (!strcmp(entries[i].name, path)) return &entries[i];
    return NULL;
}

static uint32_t library_focus_offset(const Browser *b) {
    const double offset = (double)(b->selected / GAME_COLUMNS) * TILE_STRIDE - b->scroll_to;
    const unsigned limit = GRID_BOTTOM - GRID_Y - TILE_HEIGHT;
    if (offset <= 0) return 0;
    return offset >= limit ? limit : (uint32_t)(offset + 0.5);
}

static void position_library_card(Browser *b, size_t index, uint32_t offset) {
    select_entry(b, index);
    b->library_column = index % GAME_COLUMNS;
    const size_t top = index / GAME_COLUMNS * TILE_STRIDE;
    const unsigned limit = GRID_BOTTOM - GRID_Y - TILE_HEIGHT;
    if (offset > limit) offset = limit;
    const size_t scroll = top > offset ? top - offset : 0;
    const size_t max = grid_max(b);
    b->scroll_from = b->scroll = b->scroll_to = (double)(scroll < max ? scroll : max);
}

static bool apply_launch_focus(Browser *b) {
    if (b->view != VIEW_LIBRARY || !b->launch_focus.path[0]) return false;
    const Entry *entry = find_game(b->items, b->count, b->launch_focus.path);
    if (!entry) return false;
    position_library_card(b, (size_t)(entry - b->items), b->launch_focus.offset);
    b->launch_focus.path[0] = 0;
    return true;
}

static IzLibraryFocus capture_launch_focus(const Browser *b, const char *path) {
    IzLibraryFocus focus = {0};
    if (!path || strncmp(path, sd_root, sizeof sd_root - 1)) return focus;
    const char *relative = path + sizeof sd_root - 1;
    if (strlen(relative) >= sizeof focus.path || !iz_library_game_path(relative)) return focus;
    strcpy(focus.path, relative);
    if (b->view == VIEW_LIBRARY && b->selected < b->count &&
        !strcmp(relative, b->items[b->selected].name)) focus.offset = library_focus_offset(b);
    return focus;
}

static void remember_launch_focus(Browser *b, const char *path) {
    const IzLibraryFocus focus = capture_launch_focus(b, path);
    iz_library_focus_write(b->cache_dir, &focus);
}

static bool same_game(const Entry *x, const Entry *y) {
    return !strcmp(x->name, y->name) && !strcmp(x->title, y->title) && x->bytes == y->bytes && x->title_id == y->title_id &&
        !strcmp(x->display_version, y->display_version) && !strcmp(x->nup_index, y->nup_index) &&
        x->package_version == y->package_version &&
        x->cover_offset == y->cover_offset && x->cover_size == y->cover_size && x->parts == y->parts && x->source_key == y->source_key &&
        x->art_key == y->art_key && x->nup == y->nup && x->nup_addons == y->nup_addons && x->loose == y->loose && x->split == y->split &&
        x->needs_exefs == y->needs_exefs && x->incomplete == y->incomplete &&
        x->layered_prepared == y->layered_prepared &&
        x->archive == y->archive && x->layered_only == y->layered_only && x->switch1 == y->switch1 &&
        x->switch2_edition == y->switch2_edition;
}

static void load_library_cache(Browser *b) {
    Entry *entries;
    size_t count;
    if (!iz_library_cache_read(b->cache_dir, &entries, &count, &b->cache_generation)) return;
    const size_t visible = iz_library_filter_switch1(entries, count);
    b->library_cache_filtered = visible != count;
    free(b->items);
    b->items = entries;
    b->capacity = count;
    b->count = visible;
    b->selected = b->first = b->library_column = 0;
    if (!visible) return;
    if (apply_launch_focus(b)) return;
    if (b->restore_game) {
        const Entry *entry = find_game(b->items, b->count, b->return_game);
        if (entry) {
            select_entry(b, (size_t)(entry - b->items));
            b->restore_game = false;
        }
        b->library_column = b->selected % GAME_COLUMNS;
    }
    const size_t requested = b->first / GAME_COLUMNS * TILE_STRIDE, max = grid_max(b);
    b->scroll = b->scroll_to = (double)(requested < max ? requested : max);
}

static void merge_layered_cards(Browser *b, Scan *scan) {
    static const char prepared[] = "nx2-brerun/games/";
    size_t kept = 0;
    for (size_t i = 0; i < b->scan_count; ++i) {
        const Entry *game = &scan->games[i];
        bool duplicate = false;
        if (game->title_id && game->loose && !strncmp(game->name, prepared, sizeof(prepared) - 1)) {
            const uint64_t title = game->title_id & ~UINT64_C(0xfff);
            for (size_t j = 0; j < b->scan_count; ++j) {
                const Entry *source = &scan->games[j];
                const bool matching_revision = game->nup_index[0] ?
                    source->nup && !strcmp(game->nup_index, source->nup_index) :
                    source->archive && !strcmp(game->display_version, source->display_version);
                if (matching_revision && !source->incomplete &&
                    title == (source->title_id & ~UINT64_C(0xfff))) {
                    duplicate = true;
                    break;
                }
            }
        }
        if (!duplicate && kept++ != i) scan->games[kept - 1] = *game;
    }
    b->scan_count = kept;
}

static bool current_index(void *context) {
    return !scan_was_canceled(context);
}

static void scan_finish(Browser *b, Scan *scan) {
    const bool library = b->view == VIEW_LIBRARY;
    const bool restore = library && b->restore_game;
    const bool have_path = restore || b->count;
    char path[sizeof(b->return_game)];
    if (have_path) strcpy(path, restore ? b->return_game : b->items[b->selected].name);
    const size_t found = b->scan_count;
    if (library && scan->incomplete && !scan->no_memory) {
        for (size_t i = 0; i < b->count; ++i) {
            if (scan_was_canceled(scan->job)) return;
            const Entry *old = &b->items[i];
            if (find_game(scan->games, b->scan_count, old->name)) continue;
            char absolute[512];
            FsDirEntryType type;
            if (join_path(absolute, sd_root, old->name) &&
                R_VALUE(fsFsGetEntryType(scan->sd, absolute + 5, &type)) == 0x202) continue;
            Entry *entry = new_entry(b, scan);
            if (!entry) break;
            *entry = *old;
        }
    }
    if (library && (!b->count || !scan->no_memory)) {
        /* Preserve the unfiltered discovery result for the read-only archive view.
           The normal library and its on-card cache remain launchable games only. */
        const size_t discovered = b->scan_count;
        Entry *all_sources = discovered ? malloc(discovered * sizeof(*all_sources)) : NULL;
        if (all_sources) memcpy(all_sources, scan->games, discovered * sizeof(*all_sources));
        b->scan_count = iz_library_filter_switch1(scan->games, b->scan_count);
        merge_layered_cards(b, scan);
        if (b->scan_count) qsort(scan->games, b->scan_count, sizeof(*scan->games), entry_order);
        bool changed = b->library_cache_filtered || b->count != b->scan_count || !b->cache_generation;
        for (size_t i = 0; !changed && i < b->count; ++i) changed = !same_game(&b->items[i], &scan->games[i]);
        if (scan->job && !approve_scan_publication(scan->job)) {
            free(all_sources);
            b->scanning = false;
            return;
        }
        if (!scan->incomplete && !scan->no_memory) {
            IzArchiveExcluded *excluded = all_sources ? calloc(discovered, sizeof(*excluded)) : NULL;
            size_t excluded_count = excluded ?
                iz_archive_inventory_excluded(all_sources, discovered, scan->games, b->scan_count,
                                              excluded, discovered) : 0;
            free(b->archive_excluded);
            b->archive_excluded = excluded;
            b->archive_excluded_count = excluded_count;
        }
        free(all_sources);
        if (changed && !scan->incomplete && !scan->no_memory &&
            iz_library_cache_write_checked(b->cache_dir, scan->games, b->scan_count, &b->cache_generation,
                                           current_index, scan->job)) {
            b->library_cache_filtered = false;
            for (size_t i = 0; i < b->count; ++i) {
                if (scan_was_canceled(scan->job)) break;
                if (!b->items[i].art_key) continue;
                const Entry *next = find_game(scan->games, b->scan_count, b->items[i].name);
                if (!next || next->art_key != b->items[i].art_key)
                    iz_library_cover_forget(b->cache_dir, b->items[i].art_key);
            }
        }
        free(b->items);
        b->items = scan->games;
        b->capacity = scan->game_capacity;
        b->count = b->scan_count;
        scan->games = NULL;
        b->cover_warm = 0;
    }
    if (library && (!scan->job || approve_scan_publication(scan->job))) {
        char report[512];
        FILE *file = iz_app_data_path(b->self, IZ_SCAN_LOG, report, sizeof(report)) ?
            fopen(report, "w") : NULL;
        if (file) {
            fprintf(file, "NX2 BreRun %s\nFound: %zu\nDisplayed: %zu\nResult: %s\n%s\n",
                    IZ_NUP_VERSION, found, b->count, scan->no_memory ? "Out of memory" :
                    scan->incomplete ? "Partial scan" : scan->rejects ? "Complete with skipped images" : "Complete", scan->problem);
            if (scan->rejects)
                fprintf(file, "%zu rejected game image(s), %zu listed below.\n%s",
                        scan->rejects, scan->rejects_shown, scan->rejected);
            fclose(file);
        }
    }
    if (library) {
        b->restore_game = false;
        b->library_scan_complete = !scan->no_memory && !scan->incomplete;
    }
    scan_stop(scan);
    b->scanning = false;
    if (!b->notice[0]) {
        if (scan->no_memory) notice(b, "Not enough memory to list the remaining SD entries.");
        else if (scan->incomplete) notice(b, "Some SD entries could not be scanned.");
        else if (scan->rejects) notice(b, "Some game images were skipped. See the Library scan log.");
    }
    if (!b->count) {
        b->selected = b->first = 0;
        return;
    }
    if (!library) qsort(b->items, b->count, sizeof(*b->items), entry_order);
    size_t choice = b->selected < b->count ? b->selected : b->count - 1;
    for (size_t i = 0; have_path && i < b->count; ++i)
        if (!strcmp(path, b->items[i].name)) { choice = i; break; }
    select_entry(b, choice);
    if (library) b->library_column = choice % GAME_COLUMNS;
}

static bool scan_switch1_archive(const Browser *b, const char *path, IzArchiveKind kind,
                                 bool incomplete, uint64_t *title) {
    if ((*title >> 56) == 4) return false;
    if (kind == IZ_ARCHIVE_NSZ) return true;
    IzSwitchArchivePreview info;
    if (!incomplete && iz_switch1_archive_preview(path, b->switch_keys, false, &info)) {
        if ((info.title >> 56) == 4 || (info.program_id >> 56) == 4) return false;
        if ((info.title >> 56) == 1) *title = info.title;
    }
    // XCI/NSP without readable metadata are Switch 1 sources in every library
    // root. Only positive Switch 2 identity selects the native archive route.
    return true;
}

/* A native prepared folder can also launch directly. Keep its RomFS card
 * and its own shortcut ID even when the original NUP is still in Games. */
static bool prepared_romfs_card(Entry *entry, const char *path, uint64_t title, uint64_t bytes,
                                const IzLayeredMetadata *metadata) {
    const char *relative = path + sizeof(sd_root) - 1;
    if (metadata->kind != 2 || metadata->title != title || metadata->bytes != bytes ||
        !iz_library_prepared_revision(relative, title, metadata->nup_index)) return false;
    *entry = (Entry){.bytes = bytes, .title_id = title, .loose = true};
    strcpy(entry->name, relative);
    read_game_text(path, "title.txt", entry->title, sizeof entry->title);
    if (!entry->title[0]) snprintf(entry->title, sizeof entry->title, "%s", metadata->name);
    snprintf(entry->display_version, sizeof entry->display_version, "%.*s",
             (int)sizeof entry->display_version - 1, metadata->version);
    return true;
}

static void scan_entry(Browser *b, Scan *scan, const FsDirectoryEntry *row) {
    if (!memchr(row->name, 0, sizeof(row->name)) || !row->name[0]) return;
    const bool library = b->view == VIEW_LIBRARY, saves = b->view == VIEW_SAVES;
    if (!saves && row->name[0] == '.') return;
    const bool directory = row->type == FsDirEntryType_Dir;
    if (!directory && (row->type != FsDirEntryType_File || (!saves && has_extension(row->name, ".nro")))) return;
    char path[512];
    if (saves) {
        if (!iz_save_child_path(b->save_root, scan->path, row->name, b->switch_saves_active, path, sizeof(path))) return;
        Entry *item = new_entry(b, scan);
        if (!item) return;
        *item = (Entry){.bytes = row->file_size > 0 ? (uint64_t)row->file_size : 0, .directory = directory};
        strcpy(item->name, row->name);
        return;
    }
    if (!join_path(path, scan->path, row->name)) {
        scan_problem(scan, scan->path, "Path too long under", ENAMETOOLONG);
        return;
    }
    if (directory && library) {
        if (iz_library_switch1_import_dir(path + sizeof(sd_root) - 1)) return;
        // An extracted tree is a single game. Its assets are never scanned as games.
        IzLayeredMetadata metadata;
        uint64_t direct_size, direct_id;
        const bool folder = iz_layered_folder(path, &metadata);
        const bool direct = folder && metadata.kind != 1 && metadata.kind != 4 &&
            iz_probe_loose(path, &direct_size, &direct_id);
        if (folder && !direct) {
            Entry *item = new_entry(b, scan);
            if (!item) return;
            *item = (Entry){.bytes = metadata.bytes, .title_id = metadata.title, .loose = true,
                .layered_only = true, .switch2_edition = metadata.kind == 3};
            strcpy(item->name, path + sizeof(sd_root) - 1);
            snprintf(item->title, sizeof(item->title), "%s", metadata.name);
            snprintf(item->display_version, sizeof(item->display_version), "%.*s",
                     (int)sizeof(item->display_version) - 1, metadata.version);
            snprintf(item->nup_index, sizeof item->nup_index, "%s", metadata.nup_index);
            set_art_key(item, path, true);
            return;
        }
        Entry prepared;
        if (direct && prepared_romfs_card(&prepared, path, direct_id, direct_size, &metadata)) {
            Entry *item = new_entry(b, scan);
            if (!item) return;
            *item = prepared;
            set_art_key(item, path, true);
            return;
        }
        if (direct && metadata.romfs_parts && (direct_id >> 56) == 4 &&
            metadata.title == direct_id && metadata.bytes == direct_size) {
            Entry *item = new_entry(b, scan);
            if (!item) return;
            *item = (Entry){.bytes=direct_size, .title_id=direct_id, .loose=true};
            strcpy(item->name, path + sizeof sd_root - 1);
            read_game_text(path, "title.txt", item->title, sizeof item->title);
            if (!item->title[0]) snprintf(item->title, sizeof item->title, "%s", metadata.name);
            snprintf(item->display_version, sizeof item->display_version, "%.*s",
                     (int)sizeof item->display_version - 1, metadata.version);
            set_art_key(item, path, true);
            return;
        }
        if (!scan_queue(scan, path)) scan->no_memory = true;
        return;
    }

    const char *name = library ? path + sizeof(sd_root) - 1 : row->name;
    uint64_t size = row->file_size > 0 ? (uint64_t)row->file_size : 0;
    size_t archive_length = 0;
    const IzArchiveKind archive_kind = directory ? IZ_ARCHIVE_NONE : iz_archive_kind(row->name, &archive_length);
    const bool archive_first = archive_kind && iz_archive_first(row->name);
    const bool split_archive = archive_first && row->name[archive_length];
    const bool archive = archive_first && size && iz_layered_archive(path);
    const uint64_t tagged = !directory ? iz_library_archive_tag(row->name) : 0;
    if (!directory && (library || !b->show_all) && iz_library_update_file(row->name)) {
        if (library && archive_first && size) {
            Entry *item = new_entry(b, scan);
            if (item) {
                *item = (Entry){.bytes = size, .title_id = tagged, .switch1 = true,
                                .split = split_archive, .parts = split_archive ? 0 : 1};
                strcpy(item->name, name);
                snprintf(item->title, sizeof(item->title), "%.*s", (int)archive_length - 4, row->name);
            }
        }
        return;
    }
    const bool switch1_candidate = archive_first && size && (tagged >> 56) != 4 &&
        !(tagged & 0xfff) && iz_switch1_source(path);
    NupPreview preview;
    unsigned nup_parts = 0;
    const bool nup_with_archive_name = switch1_candidate && iz_probe_nup_parts(path, &preview, &nup_parts);
    uint64_t part_stamp = 0;
    unsigned archive_parts = split_archive ? 0 : 1;
    bool archive_incomplete = false;
    if ((switch1_candidate || archive) && !nup_with_archive_name && split_archive) {
        IzSwitchArchive input;
        if (iz_archive_open(&input, path)) {
            size = iz_archive_size(&input);
            part_stamp = input.stamp;
            archive_parts = input.parts.count;
        } else archive_incomplete = true;
    }
    uint64_t switch_title = tagged;
    if (switch1_candidate && !nup_with_archive_name &&
        scan_switch1_archive(b, path, archive_kind, archive_incomplete, &switch_title)) {
        Entry *item = new_entry(b, scan);
        if (!item) return;
        *item = (Entry){.bytes = size, .switch1 = true, .title_id = switch_title,
            .split = split_archive, .incomplete = archive_incomplete, .parts = archive_parts};
        strcpy(item->name, name);
        const char *tag = strchr(row->name, '[');
        size_t title_length = tag && tagged ? (size_t)(tag - row->name) : archive_length - 4;
        while (title_length && row->name[title_length - 1] == ' ') --title_length;
        snprintf(item->title, sizeof item->title, "%.*s", (int)title_length, row->name);
        char folder[512];
        uint64_t imported_id;
        item->needs_exefs = archive_incomplete || !iz_switch1_import(path, folder, &imported_id);
        if (!item->needs_exefs) {
            item->title_id = imported_id;
            if (library) item->layered_prepared = iz_layered_switch_ready(folder, imported_id);
            read_game_text(folder, "title.txt", item->title, sizeof(item->title));
            read_game_text(folder, "version.txt", item->display_version, sizeof(item->display_version));
            if (library) set_art_key(item, folder, true);
        }
        if (library) set_archive_art_key(item, scan->sd, path, part_stamp);
        return;
    }
    if (library && !scan->checked_romfs &&
        (!strcasecmp(row->name, "romfs.bin") || !strcasecmp(row->name, "romfs.bin.00"))) {
        scan->checked_romfs = true;
        uint64_t image_size, title_id;
        if (iz_probe_loose(scan->path, &image_size, &title_id)) {
            Entry *item = new_entry(b, scan);
            if (!item) return;
            *item = (Entry){.bytes = image_size, .title_id = title_id, .loose = true, .needs_exefs = !title_id};
            IzLayeredMetadata metadata;
            item->switch2_edition = (title_id >> 56) == 1 && iz_layered_folder(scan->path, &metadata) &&
                metadata.kind == 3;
            strcpy(item->name, scan->path + sizeof(sd_root) - 1);
            read_game_text(scan->path, "title.txt", item->title, sizeof(item->title));
            set_art_key(item, scan->path, true);
            return;
        }
    }

    NupPartName part;
    const bool first_part = !directory && nup_part_start(row->name, &part);
    const Entry *cached = library && !directory ? find_game(b->items, b->count, name) : NULL;
    uint64_t key = 0;
    if (cached && cached->nup && cached->nup_index[0] && cached->nup_addons != NUP_ADDONS_UNKNOWN &&
        cached->parts && !cached->split && !cached->incomplete) {
        key = source_key(scan->sd, path, size);
        if (key && key == cached->source_key) {
            Entry *item = new_entry(b, scan);
            if (item) {
                *item = *cached;
                item->layered_prepared = iz_layered_duplicate(item->title_id, item->nup_index);
                set_art_key(item, path, false);
            }
            return;
        }
    }
    const bool candidate = !directory && (size >= 128 || first_part);
    const bool nup = nup_with_archive_name || (!switch1_candidate && candidate && iz_probe_nup_parts(path, &preview, &nup_parts));
    const bool named_nup = !directory && has_nup_name(row->name, first_part);
    if (library && named_nup && !nup) scan_reject(scan, path, "NUP header or index could not be read");
    if (library && (!nup && !archive && !named_nup)) {
        if (archive_first && !size) scan_reject(scan, path, "Switch archive is empty");
        return;
    }
    if (!library && !directory && !b->show_all && !nup && !named_nup && !archive) return;
    Entry *item = new_entry(b, scan);
    if (!item) return;
    *item = (Entry){.bytes = nup ? preview.size : size, .directory = directory,
        .nup = nup || named_nup, .split = nup ? preview.split : (archive ? split_archive : named_nup && first_part),
        .incomplete = nup ? preview.incomplete : named_nup || archive_incomplete,
        .archive = archive && !nup, .layered_only = archive && !nup,
        .title_id = nup ? preview.title_id : archive ? tagged : 0,
        .parts = nup ? nup_parts : archive ? archive_parts : 0};
    strcpy(item->name, name);
    if (archive) {
        if (library) {
            item->layered_prepared = iz_layered_extraction_ready(item->title_id);
            set_archive_art_key(item, scan->sd, path, part_stamp);
        }
        const char *label = row->name;
        size_t n = archive_length - 4;
        const char *tag = strchr(label, '[');
        if (tag && tag > label) n = (size_t)(tag - label);
        while (n && label[n - 1] == ' ') --n;
        snprintf(item->title, sizeof(item->title), "%.*s", (int)n, label);
    }
    if (nup) {
        memcpy(item->title, preview.title, sizeof(item->title));
        memcpy(item->display_version, preview.display_version, sizeof(item->display_version));
        item->package_version = preview.package_version;
        item->nup_addons = preview.addons;
        memcpy(item->nup_index, preview.index_digest, sizeof item->nup_index);
        if (library) item->layered_prepared = iz_layered_duplicate(item->title_id, item->nup_index);
        if (!item->title[0] && first_part && part.bare) {
            const char *folder = strrchr(scan->path, '/');
            if (folder) snprintf(item->title, sizeof(item->title), "%.*s", (int)sizeof(item->title) - 1, folder + 1);
        }
        item->cover_offset = preview.cover_offset;
        item->cover_size = preview.cover_size;
        if (library) {
            item->source_key = key ? key : source_key(scan->sd, path, size);
            set_art_key(item, path, false);
        }
    }
}

static bool scan_step_io(Browser *b, Scan *scan) {
    if (!b->scanning) return false;
    const size_t previous = b->count;
    const size_t previous_scan = b->scan_count;
    const uint64_t started = armGetSystemTick();
    for (unsigned budget = 0; budget < 24 && armTicksToNs(armGetSystemTick() - started) < 4000000; ++budget) {
        if (scan_was_canceled(scan->job)) break;
        if (scan->no_memory || (!scan->open && !scan->todo)) {
            scan_finish(b, scan);
            return true;
        }
        if (!scan->open) {
            PendingFolder *folder = scan->todo;
            scan->todo = folder->next;
            strcpy(scan->path, folder->path);
            free(folder);
            scan->next = scan->count = 0;
            scan->checked_romfs = false;
            const Result result = fsFsOpenDirectory(scan->sd, scan->path + 5,
                FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &scan->dir);
            scan->open = R_SUCCEEDED(result);
            if (!scan->open) scan_problem(scan, scan->path, "Open directory", result);
            continue;
        }
        if (scan->next == scan->count) {
            scan->next = 0;
            const Result result = fsDirRead(&scan->dir, &scan->count,
                sizeof(scan->rows) / sizeof(*scan->rows), scan->rows);
            if (R_FAILED(result) || !scan->count) {
                if (R_FAILED(result)) scan_problem(scan, scan->path, "Read directory", result);
                fsDirClose(&scan->dir);
                scan->open = false;
                continue;
            }
        }
        scan_entry(b, scan, &scan->rows[scan->next++]);
        if (scan->job && b->view == VIEW_FILES) publish_file_rows(scan->job, b);
    }
    return b->count != previous || (!b->count && b->scan_count != previous_scan);
}

#include "library_scan_worker.inc"

static bool scan_step(Browser *b, Scan *scan) {
    return poll_library_scan(b, scan->coordinator);
}

static void move(Browser *b, int step) {
    if (!b->count) return;
    const int rows = (int)page_size(b);
    if ((step == -rows && b->first == 0) ||
        (step == rows && b->first + (size_t)rows >= b->count)) return;
    if (step < 0) {
        const size_t back = (size_t)-step;
        select_entry(b, back > b->selected ? 0 : b->selected - back);
    } else {
        const size_t forward = (size_t)step;
        select_entry(b, forward >= b->count - b->selected ? b->count - 1 : b->selected + forward);
    }
}

static void move_game(Browser *b, int horizontal, int vertical) {
    if (!b->count) return;
    const size_t current_row = b->selected / GAME_COLUMNS;
    if (horizontal) {
        if (horizontal < 0 ? b->selected == 0 : b->selected + 1 == b->count) return;
        const size_t next = horizontal < 0 ? b->selected - 1 : b->selected + 1;
        b->launch_focus.path[0] = 0;
        b->library_column = next % GAME_COLUMNS;
        select_entry(b, next);
        return;
    }
    const size_t last = game_rows(b->count) - 1;
    const size_t step = (size_t)(vertical < 0 ? -vertical : vertical);
    const size_t row = vertical < 0 ? (step > current_row ? 0 : current_row - step) :
        (step > last - current_row ? last : current_row + step);
    if (row != current_row) {
        b->launch_focus.path[0] = 0;
        const size_t next = row * GAME_COLUMNS + b->library_column;
        select_entry(b, next < b->count ? next : b->count - 1);
    }
}

static u64 menu_buttons(bool *ready, u64 held, u64 down) {
    // Ignore the button that opened BreRun until it has been released.
    if (!*ready) {
        *ready = held == 0;
        return 0;
    }
    return down & HidNpadButton_Plus ? HidNpadButton_Plus : down;
}

static const u64 grid_up = HidNpadButton_Up | HidNpadButton_StickLUp;
static const u64 grid_down = HidNpadButton_Down | HidNpadButton_StickLDown;

#include "grid_navigation.h"

typedef struct { Dialog dialog; unsigned page; u64 axes; } NavigationPage;

static NavigationPage navigation_page(const Browser *b) {
    const u64 vertical = HidNpadButton_Up | HidNpadButton_Down;
    const u64 all = vertical | HidNpadButton_Left | HidNpadButton_Right;
    NavigationPage p = {.dialog = b->dialog};
    switch (b->dialog) {
        case DIALOG_NONE:
            p.page = b->view;
            if (b->count) p.axes = b->view == VIEW_LIBRARY ? all : vertical;
            break;
        case DIALOG_LANGUAGE: case DIALOG_GLOBAL_LANGUAGE: case DIALOG_GAME_LOG:
            p.axes = all;
            break;
        case DIALOG_OPTIONS:
            p.page = b->game_options_tools;
            p.axes = vertical;
            break;
        case DIALOG_EXTERNAL_SOURCES: case DIALOG_EXTERNAL_GAMES:
        case DIALOG_ARCHIVES: case DIALOG_SETTINGS: case DIALOG_GLOBAL_SETTINGS:
        case DIALOG_SWITCH_SAVES: case DIALOG_DIRECT_SLOT: case DIALOG_DIAGNOSTICS:
            p.axes = vertical;
            break;
        case DIALOG_SAVE_HISTORY:
            // Policy and restore-target choices require separate presses.
            if (b->history_job != HISTORY_NO_ACTION) p.page = 1;
            else if (b->history_policy) p.page = 2;
            else if (b->history_target) p.page = 3;
            else {
                p.page = b->history_menu ? 4 : b->history_details ? 5 : 6;
                p.axes = vertical;
            }
            break;
        case DIALOG_LAYERED:
            p.page = b->layered.screen;
            switch (b->layered.screen) {
                case IZ_LFS_MODSETS:
                    p.axes = all;
                    break;
                case IZ_LFS_SETTINGS: case IZ_LFS_SAVED_DATA: case IZ_LFS_DUPLICATES: case IZ_LFS_CHOOSE_ARCHIVE:
                case IZ_LFS_MODS_MENU: case IZ_LFS_CHOOSE_DONOR: case IZ_LFS_MODFILES:
                case IZ_LFS_MODPROFILES: case IZ_LFS_MODZIP: case IZ_LFS_MOD_UPLOAD: case IZ_LFS_RETURN_SELECT:
                case IZ_LFS_HOME_TITLES: case IZ_LFS_HOME_VERSIONS: case IZ_LFS_HOME_PACKS:
                case IZ_LFS_PATCHES: case IZ_LFS_PATCH_SOURCE:
                    p.axes = vertical;
                    break;
                default: break;
            }
            break;
        default: break;
    }
    return p;
}

static u64 page_buttons(NavigationRepeat *repeat, NavigationPage *previous, NavigationPage page,
                        bool ready, u64 held, u64 pressed, HidAnalogStickState left,
                        HidAnalogStickState right, uint64_t now) {
    if ((page.dialog != previous->dialog || page.page != previous->page || page.axes != previous->axes) && repeat->direction)
        repeat->blocked = true;
    *previous = page;
    return navigation_buttons(repeat, ready, page.axes, held, pressed, left, right, now);
}

static bool update_grid_scroll(Browser *b, uint64_t now) {
    const double previous = b->scroll;
    if (b->view != VIEW_LIBRARY || !b->count) {
        b->scroll = b->scroll_to = 0;
    } else {
        const double max = (double)grid_max(b);
        const double height = GRID_BOTTOM - GRID_Y;
        const double top = (double)(b->selected / GAME_COLUMNS) * TILE_STRIDE;
        double target = b->scroll_to;
        if (target > top) target = top;
        if (target < top + TILE_HEIGHT - height) target = top + TILE_HEIGHT - height;
        if (target > max) target = max;
        if (b->scroll > max) b->scroll = max;
        if (b->dialog != DIALOG_NONE) {
            b->scroll = b->scroll_to = target;
            return previous != b->scroll;
        }
        if (b->scroll_to != target) {
            // Show the new focus on the very first frame, even after a page key.
            // Keep at least a strip of its artwork inside the clipped viewport.
            const double art_top = top + TILE_ART_Y;
            b->scroll_from = b->scroll + (target - b->scroll) * 0.20;
            if (b->scroll_from < art_top + 64 - height) b->scroll_from = art_top + 64 - height;
            if (b->scroll_from > art_top + TILE_ART_HEIGHT - 64) b->scroll_from = art_top + TILE_ART_HEIGHT - 64;
            b->scroll_to = target;
            b->scroll_started = now;
        }
        if (b->scroll != b->scroll_to) {
            const double t = (double)(now - b->scroll_started) / 90000000.0;
            const double rest = 1.0 - t;
            b->scroll = t >= 1.0 ? target : target + (b->scroll_from - target) * rest * rest * rest;
            if (b->scroll > max) b->scroll = max;
        }
    }
    return previous != b->scroll;
}


typedef struct {
    IzTransfer receiver;
    Thread worker;
    bool active, restore_sleep;
    char directory[512];
    char mod_data[512];
    uint64_t mod_program;
} NetworkTransfer;

static void stop_transfer(NetworkTransfer *network);

static bool stop_mod_install(void *context) {
    NetworkTransfer *network = context;
    return atomic_load(&network->receiver.stop);
}

static bool install_transferred_mod(void *context, const char *archive, char *message, size_t room) {
    NetworkTransfer *network = context;
    return iz_modarchive_auto(network->mod_data, archive, network->mod_program, true,
                              stop_mod_install, NULL, network, message, room) >= 0;
}

static bool start_transfer(NetworkTransfer *network, Browser *b, const char *self, bool mods) {
    char destination[sizeof network->directory];
    const int n = mods ? snprintf(destination, sizeof destination, "%s/downloads", b->layered.data) :
        snprintf(destination, sizeof destination, "sdmc:/Games");
    if (n <= 0 || (size_t)n >= sizeof destination || (mods && !b->layered.data[0])) return false;
    if (network->active && network->receiver.mods == mods && !strcmp(network->directory, destination)) {
        if (b->dialog != DIALOG_TRANSFER) {
            b->transfer_visit_start = iz_transfer_totals(&network->receiver);
            b->transfer_visit = (IzTransferTotals){0};
        }
        b->dialog = DIALOG_TRANSFER;
        return true;
    }
    // Joining the current receiver saves its partial upload before changing the destination.
    stop_transfer(network);
    strcpy(network->directory, destination);
    if (!iz_network_acquire()) return false;
    const struct in_addr local = {.s_addr = (uint32_t)gethostid()};
    char ip[INET_ADDRSTRLEN];
    if (local.s_addr == INADDR_NONE || !inet_ntop(AF_INET, &local, ip, sizeof(ip)) ||
        !(mods ? iz_transfer_open_mods(&network->receiver, network->directory, b->layered.name,
                                       local.s_addr, IZ_TRANSFER_PORT, randomGet64()) :
                  iz_transfer_open(&network->receiver, network->directory, local.s_addr, IZ_TRANSFER_PORT,
                                   iz_transfer_split(self), randomGet64()))) {
        iz_network_release();
        return false;
    }
    network->receiver.logo = iz_brand;
    network->receiver.logo_size = (uintptr_t)iz_brand_end - (uintptr_t)iz_brand;
    if (mods) {
        snprintf(network->mod_data, sizeof network->mod_data, "%s", b->layered.data);
        network->mod_program = b->layered.home_catalog ? b->layered.home_revision.program : b->layered.id;
        network->receiver.install_mod = install_transferred_mod;
        network->receiver.install_context = network;
    }
    Result result = threadCreate(&network->worker, iz_transfer_run, &network->receiver,
                                 NULL, 512 * 1024, 0x2c, -2);
    if (R_SUCCEEDED(result)) {
        result = threadStart(&network->worker);
        if (R_FAILED(result)) threadClose(&network->worker);
    }
    if (R_FAILED(result)) {
        iz_transfer_close(&network->receiver);
        iz_network_release();
        return false;
    }
    bool sleep_disabled;
    network->restore_sleep = R_SUCCEEDED(appletIsAutoSleepDisabled(&sleep_disabled)) && !sleep_disabled &&
        R_SUCCEEDED(appletSetAutoSleepDisabled(true));
    network->active = true;
    snprintf(b->address, sizeof(b->address), "http://%s:%u", ip, IZ_TRANSFER_PORT);
    strcpy(b->code, network->receiver.code);
    b->transfer_mods = mods;
    snprintf(b->transfer_game, sizeof b->transfer_game, "%s", mods ? b->layered.name : "");
    b->transfer_status = IZ_TRANSFER_READY;
    b->received = b->total = 0;
    b->transfer_name[0] = 0;
    b->transfer_install_message[0] = 0;
    b->transfer_pending = b->transfer_completed = b->transfer_job = 0;
    b->transfer_visit = b->transfer_visit_start = (IzTransferTotals){0};
    if (mods) snprintf(b->transfer_directory, sizeof b->transfer_directory, "SD:%s/mods", b->layered.data + 5);
    else snprintf(b->transfer_directory, sizeof b->transfer_directory, "SD:%s", network->directory + 5);
    b->transfer_speed = b->transfer_redraw_ms = 0;
    b->transfer_eta = UINT64_MAX;
    memset(&b->transfer_queue, 0, sizeof b->transfer_queue);
    b->transfer_queue_revision = b->transfer_queue_page = 0;
    b->dialog = DIALOG_TRANSFER;
    return true;
}

static void stop_transfer(NetworkTransfer *network) {
    if (!network->active) return;
    atomic_store(&network->receiver.stop, true);
    threadWaitForExit(&network->worker);
    threadClose(&network->worker);
    iz_transfer_close(&network->receiver);
    iz_network_release();
    if (network->restore_sleep) appletSetAutoSleepDisabled(false);
    network->active = false;
}

static bool poll_transfer(const NetworkTransfer *network, Browser *b) {
    if (!network->active) return false;
    const IzTransfer *receiver = &network->receiver;
    const IzTransferStatus status = atomic_load(&receiver->status);
    const uint64_t total = atomic_load(&receiver->total), current = atomic_load(&receiver->received);
    const uint64_t received = current > total ? total : current;
    const unsigned pending = atomic_load(&receiver->pending);
    const IzTransferTotals completed = iz_transfer_totals(receiver);
    b->transfer_visit.files = completed.files - b->transfer_visit_start.files;
    b->transfer_visit.bytes = completed.bytes - b->transfer_visit_start.bytes;
    const unsigned job = atomic_load(&receiver->job);
    char name[IZ_TRANSFER_NAME_CAP];
    iz_transfer_filename(receiver, name);
    iz_transfer_install_message(receiver, b->transfer_install_message);
    const bool new_queue = atomic_load(&receiver->queue_revision) != b->transfer_queue_revision &&
        iz_transfer_queue(receiver, &b->transfer_queue, &b->transfer_queue_revision);
    if (b->transfer_queue_page * 3 >= b->transfer_queue.count) b->transfer_queue_page = 0;
    struct timespec clock; clock_gettime(CLOCK_MONOTONIC, &clock);
    const uint64_t now = (uint64_t)clock.tv_sec * 1000 + clock.tv_nsec / 1000000;
    const bool rate_fresh = now - atomic_load(&receiver->rate_updated_ms) < 2500;
    b->transfer_speed = rate_fresh ? atomic_load(&receiver->bytes_per_second) : 0;
    b->transfer_eta = rate_fresh ? atomic_load(&receiver->seconds_left) : UINT64_MAX;
    const bool timed = b->dialog == DIALOG_TRANSFER && status == IZ_TRANSFER_RECEIVING && now - b->transfer_redraw_ms >= 500;
    if (timed) b->transfer_redraw_ms = now;
    const bool changed = new_queue || timed || status != b->transfer_status || total != b->total || pending != b->transfer_pending ||
        job != b->transfer_job || strcmp(name, b->transfer_name);
    const bool progress = b->dialog == DIALOG_TRANSFER ? (received >> 20) != (b->received >> 20) :
        total && (100 * received / total) != (100 * b->received / total);
    b->transfer_status = status;
    b->received = received;
    b->total = total;
    b->transfer_pending = pending;
    b->transfer_job = job;
    strcpy(b->transfer_name, name);
    if (completed.files != b->transfer_completed) {
        b->transfer_completed = completed.files;
        if (!b->transfer_mods) b->transfer_refresh = true;
        return true;
    }
    return changed || (status == IZ_TRANSFER_RECEIVING && progress);
}

static void switch_view(Browser *b, Scan *scan, View view) {
    if (view != VIEW_LIBRARY) b->archive_return = false;
    if (b->view != view) {
        if (library_game(b)) {
            strcpy(b->return_game, b->items[b->selected].name);
            b->restore_game = true;
            b->library_first = b->first;
        }
        if (b->view == VIEW_LIBRARY) {
            scan->library_parked = true;
            scan->parked_library = b->items;
            scan->parked_count = b->count;
            scan->parked_capacity = b->capacity;
            scan->parked_selection = b->selected;
            scan->parked_scroll = b->scroll_to;
            b->items = NULL;
            b->capacity = 0;
        }
        b->count = b->selected = 0;
        b->first = view == VIEW_LIBRARY ? b->library_first : 0;
        clear_covers(b);
    }
    b->view = view;
    if (view == VIEW_LIBRARY && scan->library_parked) {
        free(b->items);
        b->items = scan->parked_library;
        b->count = scan->parked_count;
        b->capacity = scan->parked_capacity;
        select_entry(b, scan->parked_selection);
        if (b->count) b->restore_game = false;
        b->scroll = b->scroll_to = scan->parked_scroll;
        scan->parked_library = NULL;
        scan->library_parked = false;
    } else if (view == VIEW_LIBRARY && !b->count) load_library_cache(b);
    notice(b, NULL);
    scan_begin(b, scan);
}

static bool add_switch_save_folder(SaveSlotReader *reader, const char *root, const char *leaf, const char *label) {
    if (atomic_load(&reader->cancel) || reader->count >= SWITCH_SAVE_FOLDERS) return false;
    SwitchSaveFolder *entry = &reader->folders[reader->count];
    struct stat st;
    if (!join_path(entry->path, root, leaf) || lstat(entry->path, &st) || !S_ISDIR(st.st_mode)) return false;
    snprintf(entry->label, sizeof entry->label, "%s", label);
    ++reader->count;
    return true;
}

static void add_layered_slots(SaveSlotReader *reader, const char *root, bool older) {
    if (!root[0]) return;
    for (unsigned slot = 1; slot <= 9; ++slot) {
        if (atomic_load(&reader->cancel) || reader->count >= SWITCH_SAVE_FOLDERS) break;
        SwitchSaveFolder *entry = &reader->folders[reader->count];
        if (iz_layered_slot_path(root, slot, entry->path, sizeof entry->path) != IZ_SLOT_PRESENT) continue;
        snprintf(entry->label, sizeof entry->label, "LayeredFS slot %u%s", slot, older ? " (earlier folder)" : "");
        ++reader->count;
    }
}

static void read_save_slots(void *context) {
    SaveSlotReader *reader = context;
    char root[512];
    reader->resolved = iz_game_data_path(reader->self, reader->title, root, sizeof root);
    if (reader->resolved && !atomic_load(&reader->cancel)) {
        reader->selected = !reader->select_slot || iz_select_direct_slot(reader->self, reader->title, reader->select_slot);
        reader->active = iz_game_direct_slot(reader->self, reader->title);
        if (!reader->active || !iz_direct_slots_ready(root)) reader->resolved = false;
        else for (unsigned slot = 1; slot <= 9; ++slot) {
            char leaf[32], label[64];
            snprintf(leaf, sizeof leaf, "saves/direct/slot-%u", slot);
            snprintf(label, sizeof label, "Direct slot %u%s", slot, slot == reader->active ? "  /  Active" : "");
            if (add_switch_save_folder(reader, root, leaf, label)) reader->present |= 1u << slot;
        }
        add_layered_slots(reader, root, false);
    }
    atomic_store_explicit(&reader->done, true, memory_order_release);
}

static void cancel_save_slots(Browser *b) {
    if (b->slot_reader) atomic_store(&b->slot_reader->cancel, true);
}

static void close_save_reader(Browser *b) {
    threadWaitForExit(&b->slot_reader->thread);
    threadClose(&b->slot_reader->thread);
    free(b->slot_reader);
    b->slot_reader = NULL;
}

static bool save_slots_error(Browser *b, const char *reason) {
    b->switch_saves_loading = b->switch_saves_active = false;
    b->dialog = DIALOG_OPTIONS;
    notice(b, ui_label(reason));
    return true;
}

static bool poll_save_slots(Browser *b) {
    const bool wanted = (b->dialog == DIALOG_SWITCH_SAVES || b->dialog == DIALOG_DIRECT_SLOT) && b->switch_saves_loading;
    SaveSlotReader *reader = b->slot_reader;
    if (reader) {
        if (!atomic_load_explicit(&reader->done, memory_order_acquire)) return false;
        const bool current = wanted && !atomic_load(&reader->cancel) && reader->title == b->options_game.title_id &&
            reader->switch1 == b->options_game.switch1;
        if (current) {
            if (reader->resolved) {
                b->switch_save_cursor = 0;
                for (size_t i = 0; b->switch_save_focus[0] && i < reader->count; ++i)
                    if (!strcmp(reader->folders[i].path, b->switch_save_focus)) {
                        b->switch_save_cursor = i;
                        break;
                    }
                b->direct_slot = reader->active;
                b->direct_present = reader->present;
                if (reader->select_slot) {
                    if (reader->selected) {
                        b->dialog = DIALOG_SWITCH_SAVES;
                        notice(b, "Direct save slot selected.");
                    } else notice(b, "Could not save the slot selection. Previous slot kept.");
                }
                b->direct_select = 0;
                b->switch_save_count = reader->count;
                memcpy(b->switch_saves, reader->folders, reader->count * sizeof *reader->folders);
                b->switch_saves_loading = false;
            } else save_slots_error(b, "Could not locate this game's saved data.");
        }
        close_save_reader(b);
        if (current) return true;
    }
    if (!wanted) return false;
    reader = calloc(1, sizeof *reader);
    if (!reader) return save_slots_error(b, "Could not start the save folder scan.");
    reader->self = b->self;
    reader->title = b->options_game.title_id;
    reader->switch1 = b->options_game.switch1;
    reader->select_slot = b->direct_select;
    atomic_init(&reader->done, false);
    atomic_init(&reader->cancel, false);
    Result rc = threadCreate(&reader->thread, read_save_slots, reader, NULL, 0x20000, 0x32, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&reader->thread);
        if (R_FAILED(rc)) threadClose(&reader->thread);
    }
    if (R_FAILED(rc)) {
        free(reader);
        return save_slots_error(b, "Could not start the save folder scan.");
    }
    b->slot_reader = reader;
    return false;
}

static void open_saves(Browser *b) {
    cancel_save_slots(b);
    const Entry *entry = &b->options_game;
    b->save_return_view = b->view;
    snprintf(b->save_title, sizeof b->save_title, "%.127s", display_name(entry));
    strcpy(b->return_game, entry->name);
    b->switch_save_count = b->switch_save_cursor = 0;
    b->switch_save_focus[0] = 0;
    b->direct_slot = b->direct_present = b->direct_select = 0;
    b->switch_saves_loading = b->switch_saves_active = true;
    b->dialog = DIALOG_SWITCH_SAVES;
}

#include "save_history_switch.inc"
#include "game_card_worker.inc"
#include "shortcut_details.inc"
static void start_layered_work(Browser *b, const char *self, LayeredAction action);
#include "save_history_input.inc"
#include "storage_worker.inc"
#include "storage_input.inc"
#include "sd_parts_ui.inc"
static void open_layered(Browser *b, const char *self, const char *path, const Entry *entry, bool settings_only);
static bool queue_direct(Browser *b, const char *self, const char *path, uint64_t title,
                         const uint64_t profile[2]);
#include "nup_prepare_ui.inc"

static void delete_save(Browser *b, Scan *scan) {
    b->dialog = DIALOG_NONE;
    if (b->view != VIEW_SAVES || !b->count) return;
    if (b->switch_saves_active && (lfs_in_place() || lfs_language_pending())) {
        notice(b, "Restore the previous LayeredFS session before deleting saved data.");
        return;
    }
    const Entry *entry = &b->items[b->selected];
    char target[512];
    FsDirEntryType type;
    // A save row becomes selectable only after the worker closes its directory.
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd ||
        !iz_save_child_path(b->save_root, b->save_path, entry->name, b->switch_saves_active, target, sizeof(target)) ||
        R_FAILED(fsFsGetEntryType(sd, target + 5, &type)) ||
        type != (entry->directory ? FsDirEntryType_Dir : FsDirEntryType_File)) {
        notice(b, "The selected save entry is no longer available.");
    } else {
        const Result result = entry->directory ? fsFsDeleteDirectoryRecursively(sd, target + 5) :
            fsFsDeleteFile(sd, target + 5);
        notice(b, R_SUCCEEDED(result) ? "Saved data deleted." : "Could not finish deleting the selected entry.");
    }
    scan_begin(b, scan);
}

static bool delete_layered_romfs(const char *path, const Entry *game, unsigned *removed) {
    IzLayeredMetadata metadata;
    if (!iz_layered_folder(path, &metadata) || metadata.title != game->title_id || metadata.bytes != game->bytes)
        return false;
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    char image[512], files[512];
    if (!sd || !join_path(image, path, "romfs.bin") || !join_path(files, path, "romfs")) return false;
    struct stat status;
    const bool has_image = !lstat(image, &status);
    if (has_image ? (metadata.romfs_parts ? !S_ISDIR(status.st_mode) : !S_ISREG(status.st_mode)) :
        (metadata.bytes || errno != ENOENT)) return false;
    const bool has_files = !lstat(files, &status);
    if (has_files ? !S_ISDIR(status.st_mode) : errno != ENOENT) return false;
    if (has_files) {
        if (R_FAILED(fsFsDeleteDirectoryRecursively(sd, files + 5))) return false;
        ++*removed;
    }
    if (metadata.romfs_parts) {
        // Leave any newly arrived, unrelated files alone. Removing the tail first
        // leaves a contiguous image prefix if the operation is interrupted.
        for (unsigned i = metadata.romfs_parts; i > 0; --i) {
            char part[544];
            snprintf(part, sizeof part, "%s/%02u", image + 5, i - 1);
            if (R_FAILED(fsFsDeleteFile(sd, part))) return false;
            ++*removed;
        }
        if (R_FAILED(fsFsDeleteDirectory(sd, image + 5))) return false;
    } else if (has_image) {
        if (R_FAILED(fsFsDeleteFile(sd, image + 5))) return false;
        ++*removed;
    }
    return *removed != 0;
}

static void delete_game_image(Browser *b, Scan *scan) {
    const Entry *game = &b->options_game;
    char path[512];
    unsigned removed = 0;
    stop_library_scan(b, scan->coordinator);
    scan_stop(scan);
    b->dialog = DIALOG_NONE;
    b->options_from_layered = false;
    if ((game->switch1 || game->layered_only || game->loose) && lfs_in_place()) {
        notice(b, "Restore the previous LayeredFS session before deleting a game.");
        scan_begin(b, scan);
        return;
    }
    bool deleted = false;
    if (join_path(path, view_path(b), game->name)) {
        if (game->switch1 || game->archive)
            deleted = iz_delete_switch_archive(path, game->bytes, game->incomplete, &removed);
        else if (game->layered_only) deleted = delete_layered_romfs(path, game, &removed);
        else deleted = iz_delete_game_image(path, game->loose, game->bytes, game->title_id, &removed);
    }
    const Entry *card = deleted ? find_game(b->items, b->count, game->name) : NULL;
    if (card && b->view == VIEW_LIBRARY) {
        const uint64_t old_art = game->art_key;
        const size_t index = (size_t)(card - b->items);
        --b->count;
        if (index < b->count)
            memmove(b->items + index, b->items + index + 1, (b->count - index) * sizeof(*b->items));
        if (b->count) {
            const size_t next = b->selected < b->count ? b->selected : b->count - 1;
            b->library_column = next % GAME_COLUMNS;
            select_entry(b, next);
        } else b->selected = b->first = 0;
        if (iz_library_cache_write(b->cache_dir, b->items, b->count, &b->cache_generation))
            iz_library_cover_forget(b->cache_dir, old_art);
    }
    notice(b, deleted ? "Game image deleted." : removed ? "Some image parts could not be deleted." :
           "Could not delete this game image. Check the SD card and try again.");
    scan_begin(b, scan);
}

static bool clear_save_directory(FsFileSystem *sd, const char *path, unsigned *cleared) {
    struct stat status;
    if (lstat(path, &status)) return errno == ENOENT;
    if (!S_ISDIR(status.st_mode) || R_FAILED(fsFsCleanDirectoryRecursively(sd, path + 5))) return false;
    ++*cleared;
    return true;
}

static bool clear_game_save_dirs(FsFileSystem *sd, const char *root, unsigned *cleared) {
    if (!root[0]) return false;
    char path[512], saves[512];
    if (!join_path(saves, root, "saves")) return false;
    bool ok = join_path(path, saves, "direct") && clear_save_directory(sd, path, cleared);
    for (unsigned i = 1; i <= 9; ++i) {
        if (!iz_game_slot_path(root, i, path, sizeof path) || !clear_save_directory(sd, path, cleared)) ok = false;
    }
    return ok;
}

static void delete_all_saves(Browser *b, const char *self) {
    b->dialog = DIALOG_NONE;
    b->options_from_layered = false;
    if (lfs_in_place() || lfs_language_pending()) {
        notice(b, "Restore the previous LayeredFS session before deleting saved data.");
        return;
    }
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd || !self || strncmp(self, sd_root, sizeof sd_root - 1) || !b->options_game.title_id) {
        notice(b, "Could not locate this game's saved data.");
        return;
    }
    unsigned cleared = 0;
    bool ok = true;
    char root[512];
    ok = iz_game_data_path(self, b->options_game.title_id, root, sizeof root) &&
        clear_game_save_dirs(sd, root, &cleared);
    notice(b, !ok ? "Could not finish deleting this game's saved data." :
           cleared ? "Saved data deleted." : "This game has no saved data.");
}

static void open_game_settings(Browser *b, const char *self) {
    const Entry *game = &b->options_game;
    b->game_settings_title = game->title_id;
    b->settings = iz_load_game_settings(self, b->game_settings_title, game->switch1);
    b->original_settings = b->settings;
    b->original_global_settings = iz_load_library_settings();
    b->requested_room = b->settings.room;
    b->game_setting = GAME_SETTING_LANGUAGE;
    b->dialog = DIALOG_SETTINGS;
}

static void confirm_game_settings(Browser *b, bool exit) {
    b->settings_return = b->dialog;
    b->settings_discard = false;
    b->settings_error = false;
    b->settings_exit = exit;
    b->dialog = DIALOG_CONFIRM_SETTINGS;
}

static void edit_language(IzGameLanguage *selected, unsigned count, u64 keys) {
    const unsigned language = *selected;
    if ((keys & (HidNpadButton_Up | HidNpadButton_StickLUp)) && language >= LANGUAGE_COLUMNS)
        *selected -= LANGUAGE_COLUMNS;
    else if ((keys & (HidNpadButton_Down | HidNpadButton_StickLDown)) && language + LANGUAGE_COLUMNS < count)
        *selected += LANGUAGE_COLUMNS;
    else if ((keys & (HidNpadButton_Left | HidNpadButton_StickLLeft)) && language % LANGUAGE_COLUMNS)
        --*selected;
    else if ((keys & (HidNpadButton_Right | HidNpadButton_StickLRight)) &&
             language % LANGUAGE_COLUMNS < LANGUAGE_COLUMNS - 1 && language + 1 < count)
        ++*selected;
}

// A fingerprint identifies the installed file. The running HEN may be a different build.
static bool known_external_romfs_file(const char *path) {
    // nx2-flow v0.5.0–v0.6.1 shipped these two variants of kaihen/bin/hen/main.
    static const struct { size_t size; uint8_t digest[32]; } images[] = {
        {229111, {0xa8, 0xd3, 0x8a, 0x94, 0xee, 0x77, 0x39, 0xeb, 0x0d, 0x8d, 0xe7, 0x7d, 0xac, 0xca, 0x6b, 0xf1,
         0xda, 0x55, 0x79, 0x37, 0x66, 0x89, 0x1c, 0xdb, 0xd2, 0x39, 0x72, 0xaa, 0xac, 0x00, 0xcb, 0xb0}},
        {234277, {0x2d, 0x52, 0x8f, 0x21, 0x35, 0x82, 0x1e, 0x1a, 0x0c, 0xd7, 0x80, 0x25, 0xd5, 0xc3, 0x9c, 0xdb,
         0x20, 0xbc, 0x19, 0xe3, 0x38, 0x78, 0xa6, 0xe2, 0xe8, 0x71, 0x3f, 0xde, 0x48, 0xde, 0x9d, 0xe9}},
    };
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    struct stat st;
    bool match = false;
    if (!fstat(fileno(f), &st) && S_ISREG(st.st_mode)) {
        for (size_t i = 0; i < sizeof images / sizeof images[0]; ++i) {
            if (st.st_size != (off_t)images[i].size) continue;
            Sha256Context sha;
            sha256ContextCreate(&sha);
            uint8_t block[8192], actual[32];
            size_t remaining = images[i].size;
            while (remaining) {
                size_t want = remaining < sizeof block ? remaining : sizeof block;
                if (fread(block, 1, want, f) != want) break;
                sha256ContextUpdate(&sha, block, want);
                remaining -= want;
            }
            if (!remaining && fgetc(f) == EOF && !ferror(f)) {
                sha256ContextGetHash(&sha, actual);
                match = memcmp(actual, images[i].digest, sizeof actual) == 0;
            }
        }
    }
    return fclose(f) == 0 && match;
}

static IzPathHost observe_paths_setting(Browser *b) {
    LfsSupport live = iz_path_observe(&b->layered.paths_grant);
    b->layered.support.confirmed_paths = b->session_paths = live.confirmed_paths;
    IzPathHost host = iz_path_host(&live);
    b->paths_host_unavailable = !host.pid;
    return host;
}

static void toggle_paths_setting(Browser *b) {
    IzPathHost host = observe_paths_setting(b);
    if (b->draft_paths) {
        b->draft_paths = false;
        b->draft_paths_host = (IzPathHost){0};
    } else {
        b->draft_paths_host = host;
        b->draft_paths = host.pid != 0;
    }
}

static void save_paths_setting(Browser *b) {
    IzPathHost host = observe_paths_setting(b);
    const bool lost = b->draft_paths && !iz_path_same_host(b->draft_paths_host, host);
    b->layered.paths_grant = !lost && b->draft_paths ? host : (IzPathHost){0};
    b->layered.support.confirmed_paths = b->session_paths = b->draft_paths = b->layered.paths_grant.pid != 0;
    if (lost) notice(b, ui_label("Host changed or is unavailable. External paths are off."));
}

static void open_global_settings(Browser *b) {
    b->global_settings = b->original_global_settings = iz_load_library_settings();
    b->known_paths_file = known_external_romfs_file("sdmc:/kaihen/bin/hen/main");
    b->draft_paths_host = observe_paths_setting(b);
    b->draft_paths = b->session_paths;
    b->global_setting = GLOBAL_LANGUAGE;
    b->dialog = DIALOG_GLOBAL_SETTINGS;
}

static void update_global_settings(Browser *b, u64 keys) {
    const u64 up = HidNpadButton_Up | HidNpadButton_StickLUp;
    const u64 down = HidNpadButton_Down | HidNpadButton_StickLDown;
    const u64 left = HidNpadButton_Left | HidNpadButton_StickLLeft;
    const u64 right = HidNpadButton_Right | HidNpadButton_StickLRight;
    if (b->dialog == DIALOG_GLOBAL_LANGUAGE) {
        if (keys & (HidNpadButton_A | HidNpadButton_B)) b->dialog = DIALOG_GLOBAL_SETTINGS;
        else edit_language(&b->global_settings.language, IZ_LANGUAGE_DEFAULT, keys);
    } else if (b->dialog == DIALOG_CONFIRM_GLOBAL) {
        if (keys & HidNpadButton_B) b->dialog = DIALOG_GLOBAL_SETTINGS;
        else if (keys & up) b->settings_discard = false;
        else if (keys & down) b->settings_discard = true;
        else if (keys & HidNpadButton_A) {
            const bool disk_changes = global_disk_settings_dirty(b);
            b->settings_error = !b->settings_discard && disk_changes && !iz_save_library_settings(&b->global_settings);
            if (!b->settings_error) {
                if (!b->settings_discard) {
                    b->original_global_settings = b->global_settings;
                    save_paths_setting(b);
                }
                b->dialog = DIALOG_NONE;
            }
        }
    } else if (keys == HidNpadButton_Y && global_settings_dirty(b)) {
        b->global_settings = b->original_global_settings;
        b->draft_paths = b->session_paths;
        b->dialog = DIALOG_NONE;
    } else if (keys & HidNpadButton_B) {
        b->dialog = DIALOG_NONE;
        b->settings_discard = b->settings_error = false;
        if (review_global_settings(b)) b->dialog = DIALOG_CONFIRM_GLOBAL;
        else if (global_disk_settings_dirty(b)) {
            if (iz_save_library_settings(&b->global_settings)) b->original_global_settings = b->global_settings;
            else {
                b->settings_error = true;
                b->dialog = DIALOG_CONFIRM_GLOBAL;
            }
        }
    } else if ((keys & up) && b->global_setting > 0) --b->global_setting;
    else if ((keys & down) && b->global_setting + 1 < GLOBAL_SETTING_COUNT) ++b->global_setting;
    else if (b->global_setting == GLOBAL_LANGUAGE && (keys & HidNpadButton_A)) b->dialog = DIALOG_GLOBAL_LANGUAGE;
    else if (b->global_setting == GLOBAL_AUTO_CLEAN && (keys & (HidNpadButton_A | left | right)))
        b->global_settings.auto_clean = !b->global_settings.auto_clean;
    else if (b->global_setting == GLOBAL_PROGRESS && (keys & (left | right | HidNpadButton_A)))
        b->global_settings.progress_screens = !b->global_settings.progress_screens;
    else if (b->global_setting == GLOBAL_PATHS && (keys & (left | right | HidNpadButton_A)))
        toggle_paths_setting(b);
    else if (b->global_setting == GLOBAL_SAVE_SLOT && (keys & (left | right | HidNpadButton_A))) {
        const unsigned step = keys & left ? 7 : 9;
        b->global_settings.save_slot = (b->global_settings.save_slot + step) % 9 + 1;
    }
}

static void edit_memory(Browser *b, u64 keys) {
    static const unsigned rooms[] = {IZ_ROOM_DEFAULT_MIB, 512, 768, 1024, 1536, 2048, 2560, IZ_ROOM_MAX_MIB};
    const u64 left = HidNpadButton_Left | HidNpadButton_StickLLeft;
    const u64 right = HidNpadButton_Right | HidNpadButton_StickLRight;
    if (b->dialog == DIALOG_REPORTED_MEMORY) {
        if (keys & HidNpadButton_Y) {
            b->settings.learned = (IzLearnedMemory){.enabled = b->settings.learned.enabled};
            return;
        }
        if ((keys & HidNpadButton_X) && !b->settings.reported_mib) {
            b->settings.learned = (IzLearnedMemory){.enabled = !b->settings.learned.enabled};
            return;
        }
        const int step = keys & (HidNpadButton_L | HidNpadButton_R) ? 1024 : IZ_REPORTED_STEP_MIB;
        if (keys & (left | HidNpadButton_L))
            b->settings.reported_mib = iz_step_reported_mib(b->settings.reported_mib, -step);
        else if (keys & (right | HidNpadButton_R))
            b->settings.reported_mib = iz_step_reported_mib(b->settings.reported_mib, step);
    } else if (b->dialog == DIALOG_EXEFS) {
        const unsigned step = keys & (HidNpadButton_L | HidNpadButton_R) ? 128 : 8;
        unsigned *budget = &b->settings.exefs_budget;
        if (keys & (left | HidNpadButton_L))
            *budget = *budget <= IZ_EXEFS_MIN_MIB ? 0 :
                *budget < IZ_EXEFS_MIN_MIB + step ? IZ_EXEFS_MIN_MIB : *budget - step;
        else if (keys & (right | HidNpadButton_R))
            *budget = !*budget ? IZ_EXEFS_MIN_MIB :
                *budget > IZ_EXEFS_MAX_MIB - step ? IZ_EXEFS_MAX_MIB : *budget + step;
        else return;
        b->settings.room = iz_room_for_exefs(b->requested_room, *budget);
    } else if (keys & left) {
        const unsigned minimum = min_room_for_settings(b);
        if (b->settings.room <= minimum) return;
        b->requested_room = minimum;
        for (size_t i = sizeof(rooms) / sizeof(*rooms); i-- > 0;)
            if (rooms[i] < b->settings.room && rooms[i] >= minimum) {
                b->requested_room = rooms[i];
                break;
            }
        b->settings.room = b->requested_room;
    } else if (keys & right) {
        for (size_t i = 0; i < sizeof(rooms) / sizeof(*rooms); ++i)
            if (rooms[i] > b->settings.room && rooms[i] >= min_room_for_settings(b)) {
                b->requested_room = b->settings.room = rooms[i];
                break;
            }
    }
}


static void read_switch_content(Browser *b) {
    char update[512], imported[512];
    IzSwitchArchivePreview info;
    b->switch_update_name[0] = b->switch_update_error[0] = 0;
    b->switch_update_display_version[0] = 0;
    b->switch_update_bytes = b->switch_update_version = 0;
    b->switch_update_imported = b->switch_update_embedded = false;
    const char *source = b->switch_update_source;
    const IzArchiveKind kind = iz_archive_kind(source, NULL);
    b->switch_update_toggle = false;
    b->switch_update_enabled = true;
    if (!*source) { strcpy(b->switch_update_error, "The source path is unavailable."); return; }
    if (!iz_archive_updates_enabled(source, &b->switch_update_enabled)) {
        strcpy(b->switch_update_error, "Could not read the update preference.");
        return;
    }
    if (iz_switch1_update_available(source, update, &b->switch_update_bytes, NULL))
        snprintf(b->switch_update_name, sizeof b->switch_update_name, "%s", strrchr(update, '/') + 1);
    b->switch_update_toggle = b->switch_update_name[0] && (kind == IZ_ARCHIVE_NSP || kind == IZ_ARCHIVE_NSZ);
    if (iz_switch1_update_preview(source, b->switch_keys, &info)) {
        b->switch_update_version = info.update_version;
        b->switch_update_embedded = info.embedded_update;
        snprintf(b->switch_update_display_version, sizeof b->switch_update_display_version, "%s", info.update_display_version);
    } else strcpy(b->switch_update_error, "Could not read update metadata. Check the source files and prod.keys.");
    uint64_t title;
    if (b->switch_update_name[0] || b->switch_update_embedded)
        b->switch_update_imported = b->switch_update_enabled && iz_switch1_import(source, imported, &title);
}

static void open_switch_content(Browser *b, const Entry *game) {
    b->content_return = b->dialog;
    b->switch_update_source[0] = 0;
    join_path(b->switch_update_source, view_path(b), game->name);
    start_layered_work(b, b->self, LAYERED_UPDATE_READ);
}

static void reset_game_setting(Browser *b) {
    const IzGameSettings defaults = iz_default_game_settings(b->game_settings_title, b->options_game.switch1);
    switch (b->game_setting) {
        case GAME_SETTING_LANGUAGE: b->settings.language = defaults.language; break;
        case GAME_SETTING_ROOM:
            b->requested_room = defaults.room;
            b->settings.room = iz_room_for_exefs(b->requested_room, b->settings.exefs_budget);
            break;
        case GAME_SETTING_EXEFS:
            b->settings.exefs_budget = defaults.exefs_budget;
            b->settings.room = iz_room_for_exefs(b->requested_room, defaults.exefs_budget);
            break;
        case GAME_SETTING_REPORTED:
            b->settings.reported_mib = defaults.reported_mib;
            b->settings.learned = defaults.learned;
            break;
        case GAME_SETTING_NATIVE_NVN: b->settings.native_nvn = defaults.native_nvn; break;
    }
}

static void finish_game_settings(Browser *b, const char *self) {
    if (!b->settings_discard) {
        if (min_room_for_settings(b) > b->settings.room) return;
        if (b->options_game.switch1) {
            start_layered_work(b, self, LAYERED_SAVE_SWITCH_SETTINGS);
            return;
        }
        b->settings_error = !iz_save_game_settings(self, b->game_settings_title, false, &b->settings);
        if (b->settings_error) return;
    } else b->settings = b->original_settings;
    b->exit_requested = b->settings_exit;
    b->dialog = DIALOG_OPTIONS;
}

static void update_game_settings(Browser *b, const char *self, u64 keys) {
    const u64 up = HidNpadButton_Up | HidNpadButton_StickLUp;
    const u64 down = HidNpadButton_Down | HidNpadButton_StickLDown;
    const Entry *game = &b->options_game;
    if (b->dialog == DIALOG_SETTINGS) {
        if (keys == HidNpadButton_Y && settings_dirty(b)) {
            b->settings = b->original_settings;
            b->dialog = DIALOG_OPTIONS;
        } else if (keys & HidNpadButton_B) {
            if (settings_dirty(b)) {
                confirm_game_settings(b, false);
                finish_game_settings(b, self);
            } else b->dialog = DIALOG_OPTIONS;
        } else if (keys & HidNpadButton_A) {
            switch (b->game_setting) {
                case GAME_SETTING_ROOM: b->dialog = DIALOG_ROOM; break;
                case GAME_SETTING_EXEFS: b->dialog = DIALOG_EXEFS; break;
                case GAME_SETTING_REPORTED: b->dialog = DIALOG_REPORTED_MEMORY; break;
                case GAME_SETTING_LANGUAGE: b->dialog = DIALOG_LANGUAGE; break;
                case GAME_SETTING_NATIVE_NVN: b->settings.native_nvn = !b->settings.native_nvn; break;
                case GAME_SETTING_RESET: {
                    const unsigned direct_slot = b->settings.direct_slot;
                    const bool dlc_enabled = b->settings.dlc_enabled;
                    b->settings = iz_default_game_settings(b->game_settings_title, game->switch1);
                    b->settings.direct_slot = direct_slot;
                    b->settings.dlc_enabled = dlc_enabled;
                    b->requested_room = b->settings.room;
                    break;
                }
            }
        } else if ((keys & HidNpadButton_X) && b->game_setting < GAME_SETTING_RESET &&
                   game_setting_visible(game, b->game_setting)) {
            reset_game_setting(b);
        } else if ((keys & up) && b->game_setting > GAME_SETTING_LANGUAGE) {
            do { --b->game_setting; } while (!game_setting_visible(game, b->game_setting));
        } else if ((keys & down) && b->game_setting < GAME_SETTING_RESET) {
            do { ++b->game_setting; } while (!game_setting_visible(game, b->game_setting));
        }
        return;
    }
    if (b->dialog == DIALOG_CONFIRM_SETTINGS) {
        if (keys & HidNpadButton_B) {
            b->settings_exit = false;
            b->dialog = b->settings_return;
        } else if (keys & HidNpadButton_A) {
            finish_game_settings(b, self);
        } else if (keys & up) {
            b->settings_discard = false;
        } else if (keys & down) {
            b->settings_discard = true;
        }
        return;
    }
    if (keys & (HidNpadButton_A | HidNpadButton_B)) b->dialog = DIALOG_SETTINGS;
    else if (b->dialog == DIALOG_LANGUAGE) edit_language(&b->settings.language, IZ_LANGUAGE_COUNT, keys);
    else edit_memory(b, keys);
}

static bool diagnostic_image_path(const Browser *b, const Entry *game, char path[512]) {
    if (b->layered_recovery_tools || b->options_from_layered) {
        if (!b->layered.path[0]) return false;
        snprintf(path, 512, "%s", b->layered.path);
        return true;
    }
    return join_path(path, view_path(b), game->name);
}

static void open_diagnostics(Browser *b, bool for_game) {
    if (!for_game) b->options_game.name[0] = 0;
    b->diagnostic_nup[0] = 0;
    char folder[512];
    const Entry *game = &b->options_game;
    if (for_game && game->loose && diagnostic_image_path(b, game, folder))
        iz_layered_source_nup(folder, game->title_id, b->diagnostic_nup, sizeof b->diagnostic_nup);
    b->diagnostic = for_game ? DIAG_IMAGE : b->recovery_retry ? DIAG_RECOVERY : DIAG_SCAN;
    b->diagnostic_status = NULL;
    u64 used = 0, total = 0;
    const bool have_memory = R_SUCCEEDED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) &&
                             R_SUCCEEDED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0));
    const AppletType type = appletGetAppletType();
    const bool application = type == AppletType_Application || type == AppletType_SystemApplication;
    const char *kind = b->host_platform == IZ_HOST_SWITCH1 ? "Switch 1 host" :
        b->host_platform == IZ_HOST_SWITCH2 ? "Switch 2 host" : application ? "Application" : "Applet";
    const u32 version = hosversionGet();
    char host[24] = "unavailable";
    if (b->host_program_id) snprintf(host, sizeof(host), "%016llX", (unsigned long long)b->host_program_id);
    snprintf(b->diagnostic_host, sizeof(b->diagnostic_host), "%s  /  Program ID %s  /  Horizon %u.%u.%u",
             kind, host,
             HOSVER_MAJOR(version), HOSVER_MINOR(version), HOSVER_MICRO(version));
    char memory[88] = "Process memory unavailable";
    if (have_memory)
        snprintf(memory, sizeof(memory), "Process memory  %llu MiB used / %llu MiB total",
                 (unsigned long long)(used >> 20), (unsigned long long)(total >> 20));
    const bool loader = smGetServiceOverride(smEncodeName("ldr:ro")) != INVALID_HANDLE;
    snprintf(b->diagnostic_memory, sizeof(b->diagnostic_memory), "%s  /  ldr:ro %s",
             memory, loader ? "available" : "unavailable");
    b->dialog = DIALOG_DIAGNOSTICS;
}

#include "layered/recovery_retry.inc"

static void launch_with_profile(Browser *b, const char *self);

static size_t last_log_page(const IzDiagnosticLog *log) {
    return log->lines > DIAG_LOG_ROWS ? log->lines - DIAG_LOG_ROWS : 0;
}

static void open_diagnostic_log(Browser *b, const char *self, const Entry *game) {
    b->return_snapshot = (IzReturnSnapshot){0};
    b->log_profile_retry = false;
    char *path = b->log_path;
    const char *error = "Could not locate this log on the SD card.";
    bool found;
    if (b->diagnostic == DIAG_SUPPORT) {
        LfsSupport live = iz_path_observe(&b->layered.paths_grant);
        b->layered.support.confirmed_paths = live.confirmed_paths;
        if (!iz_layered_environment(self, &live, game && game->name[0] ? game->title_id : b->host_program_id)) {
            b->diagnostic_ok = false;
            b->diagnostic_status = "Could not write a fresh host report. Check the SD card.";
            return;
        }
    }
    if (b->diagnostic == DIAG_KAIHEN_STATUS || b->diagnostic == DIAG_RESTORE_LOG) {
        strcpy(path, b->diagnostic == DIAG_KAIHEN_STATUS ? kaihen_status : restore_log);
        found = true;
    } else if (b->diagnostic >= DIAG_LAUNCH_LOG) {
        static const char *const paths[DIAG_COUNT] = {
            [DIAG_LAUNCH_LOG] = IZ_LAUNCH_LOG, [DIAG_PREPARE] = IZ_LAYERED_PREPARE_LOG,
            [DIAG_SUPPORT] = IZ_LAYERED_STATUS_LOG, [DIAG_DONORS] = IZ_LAYERED_DONORS_LOG,
            [DIAG_TIMING] = IZ_LAYERED_TIMING_LOG, [DIAG_SCAN] = IZ_SCAN_LOG
        };
        found = iz_app_data_path(self, paths[b->diagnostic], path, sizeof(b->log_path));
    } else if (b->diagnostic == DIAG_PREVIOUS_GAME_LOG) {
        found = diagnostic_available(game, DIAG_PREVIOUS_GAME_LOG) &&
            iz_game_data_path(self, game->title_id, path, sizeof(b->log_path));
        if (found && !iz_diagnostic_previous_log_path(path, sizeof(b->log_path))) {
            found = false;
            error = "No previous game log saved yet.";
        }
    } else if ((b->diagnostic == DIAG_CRASH || b->diagnostic == DIAG_PREVIOUS_CRASH) && !game->switch1) {
        found = iz_game_data_path(self, game->title_id, path, sizeof(b->log_path));
        if (found && !iz_diagnostic_crash_path(path, sizeof(b->log_path), b->diagnostic == DIAG_PREVIOUS_CRASH)) {
            found = false;
            error = "No saved crash report yet.";
        }
    } else if (b->diagnostic == DIAG_PREVIOUS_CRASH) {
        found = false;
        error = "Previous loader crash reports are available for direct Switch 2 launches.";
    } else {
        const char *filename = b->diagnostic == DIAG_LAST_GAME ? "/" IZ_LAST_LAUNCH_LOG : b->diagnostic == DIAG_CRASH ? "/crash.txt" :
            b->diagnostic == DIAG_LAYERED_LOG ? "/layered-log.txt" : "/log.txt";
        const size_t room = sizeof(b->log_path) - strlen(filename);
        if (b->diagnostic == DIAG_LAYERED_LOG || b->diagnostic == DIAG_LAST_GAME)
            found = iz_layered_game_data(self, game->title_id, game->switch1, path, room);
        else if (game->switch1) found = iz_switch1_data_location(self, game->title_id, path, room);
        else found = iz_game_data_path(self, game->title_id, path, room);
        if (found) strcat(path, filename);
        if (found && b->diagnostic == DIAG_LAST_GAME) {
            IzTitleDataCandidates folders;
            found = iz_layered_data_candidates(self, game->title_id, game->switch1, &folders) &&
                iz_locate_last_launch_report(&folders, game->title_id, path, sizeof b->log_path, &error);
        }
    }
    const bool opened = found && (b->diagnostic == DIAG_LAST_GAME
        ? iz_read_last_launch_log(path, &b->log, &error)
        : iz_read_diagnostic_log(path, &b->log, &error));
    if (!opened) {
        b->diagnostic_status = ui_label(error);
        b->diagnostic_ok = false;
        return;
    }
    if (b->diagnostic == DIAG_LAST_GAME && !b->log.cropped && !b->log.tail_unavailable) {
        IzLaunchObservation now = {0};
        u64 viewer_pid = 0;
        char note[320];
        if (R_SUCCEEDED(svcGetProcessId(&viewer_pid, CUR_PROCESS_HANDLE)))
            iz_read_launch_observation(&now);
        if (iz_observe_return(b->log.text, game->title_id, viewer_pid, &now, note, sizeof note))
            iz_append_diagnostic_note(&b->log, note);
        iz_append_launch_recovery(path, game->title_id, &b->log);
        if (!game->switch1)
            iz_review_native_startup(path, game->title_id, &b->log, time(NULL), iz_read_startup_fault);
        IzReturnSnapshot offer = {0};
        if (iz_return_snapshot_offer(path, game->title_id, &offer)) b->return_snapshot = offer;
    }
    b->diagnostic_status = NULL;
    const char *leaf = strrchr(path, '/');
    b->log_profile_retry = b->diagnostic == DIAG_CRASH && game->name[0] && leaf && !strcmp(leaf + 1, IZ_CRASH_CURRENT) &&
        !b->layered_recovery_tools && game_option_available(game, GAME_OPTION_DIRECT_PROFILE) &&
        iz_diagnostic_profile_failure(&b->log);
    b->log_export_name[0] = '\0';
    b->log_first = b->log.tail_unavailable ? 0 : last_log_page(&b->log);
    b->log_column = 0;
    b->dialog = DIALOG_GAME_LOG;
}

static bool check_switch_image(const Browser *b, const Entry *game, const char *path, const char **status) {
    IzSwitchArchive archive;
    const IzArchiveKind kind = iz_archive_kind(path, NULL);
    if (game->incomplete || kind == IZ_ARCHIVE_NONE || !iz_archive_open(&archive, path)) {
        *status = "Could not open the archive. Check the first file and the sequence of parts.";
        return false;
    }
    const bool header = kind == IZ_ARCHIVE_XCI
        ? iz_archive_visit_xci(&archive, NULL, NULL)
        : iz_archive_check_pfs0(nup_parts_read, &archive.parts, iz_archive_size(&archive));
    iz_archive_close(&archive);
    if (!header) {
        *status = "The archive header or file table is incomplete or invalid. Check the dump and its parts.";
        return false;
    }
    if (!game->switch1) {
        *status = "Archive header and part numbering checked.";
        return true;
    }
    if (!b->switch_keys[0]) {
        *status = "Archive header and part numbering checked. Add prod.keys to check title and update metadata.";
        return true;
    }
    IzSwitchArchivePreview info;
    if (!iz_switch1_archive_preview(path, b->switch_keys, false, &info)) {
        *status = "Could not read the archive metadata. Check the dump and prod.keys.";
        return false;
    }
    *status = "Archive header, part numbering and title metadata checked.";
    return true;
}

static bool return_from_recovery_tool(Browser *b) {
    if (!b->layered_recovery_tools) return false;
    b->layered_recovery_tools = false;
    b->dialog = DIALOG_LAYERED;
    return true;
}

static void open_return_snapshot(Browser *b) {
    b->return_snapshot_parent = b->dialog;
    b->return_snapshot_finished = false;
    b->return_snapshot_automatic = false;
    b->return_snapshot_message[0] = 0;
    const Entry *game = NULL;
    if (b->options_game.name[0] && b->options_game.title_id == b->return_snapshot.game) {
        game = &b->options_game;
    } else {
        for (size_t i = 0; i < b->count; ++i) {
            if (b->items[i].title_id == b->return_snapshot.game) { game = &b->items[i]; break; }
        }
    }
    snprintf(b->return_snapshot_name, sizeof b->return_snapshot_name, "%s", game ? display_name(game) : "");
    b->dialog = DIALOG_RETURN_SNAPSHOT;
}

static void check_diagnostic_source(Browser *b) {
    const Entry *game = &b->options_game;
    char folder[512], source[512];
    const char *status = "The recorded source NUP moved or changed. Reopen Diagnostics to refresh.";
    b->diagnostic_ok = false;
    if (diagnostic_image_path(b, game, folder) &&
        iz_layered_source_nup(folder, game->title_id, source, sizeof source) &&
        !strcmp(source, b->diagnostic_nup)) {
        b->diagnostic_ok = iz_check_game_image(source, false, game->title_id, &status);
        if (b->diagnostic_ok) status = "Source NUP index, size and game title checked.";
    } else b->diagnostic_nup[0] = 0;
    b->diagnostic_status = status;
}

static bool update_diagnostics(Browser *b, const char *self, u64 keys) {
    if (!keys) return false;
    if (keys & HidNpadButton_B) {
        if (b->dialog == DIALOG_GAME_LOG) {
            free(b->log.text);
            b->log = (IzDiagnosticLog){0};
            b->diagnostic_status = NULL;
            b->log_profile_retry = false;
            b->dialog = b->direct_error_log ? DIALOG_LAUNCH_ERROR : DIALOG_DIAGNOSTICS;
            b->direct_error_log = false;
        } else if (b->direct_error_log) {
            b->direct_error_log = false;
            b->dialog = DIALOG_LAUNCH_ERROR;
        } else if (!return_from_recovery_tool(b)) {
            b->dialog = b->options_game.name[0] ? DIALOG_OPTIONS : DIALOG_NONE;
        }
        return true;
    }
    const bool up = keys & (HidNpadButton_Up | HidNpadButton_StickLUp);
    const bool down = keys & (HidNpadButton_Down | HidNpadButton_StickLDown);
    if (b->dialog == DIALOG_GAME_LOG) {
        if ((keys & HidNpadButton_Y) && b->diagnostic == DIAG_LAST_GAME && b->return_snapshot.game) {
            open_return_snapshot(b);
            return true;
        }
        if (keys & HidNpadButton_X) {
            const bool shared = b->diagnostic >= DIAG_LAUNCH_LOG;
            const char *title = shared ? IZ_NUP_TITLE : display_name(&b->options_game);
            const char *kind = b->diagnostic == DIAG_LAUNCH_LOG ? "Launch errors" : diagnostic_labels[b->diagnostic];
            b->log_export_name[0] = '\0';
            const bool saved = iz_app_data_path(self, IZ_LOG_EXPORT_DIRECTORY,
                                              b->log_export_folder, sizeof(b->log_export_folder)) &&
                (b->diagnostic == DIAG_LAST_GAME ?
                 iz_export_diagnostic_view(&b->log, b->log_export_folder, title, kind, b->log_export_name) :
                 iz_export_diagnostic_log(b->log_path, b->log_export_folder, title, kind, b->log_export_name));
            b->diagnostic_status = saved ? NULL : "Could not export the log to the SD card.";
            return true;
        }
        if ((keys & HidNpadButton_Y) && b->log_profile_retry) {
            b->log_export_name[0] = '\0';
            launch_with_profile(b, self);
            return true;
        }
        const int step = up ? -1 : down ? 1 : keys & HidNpadButton_L ? -DIAG_LOG_ROWS :
            keys & HidNpadButton_R ? DIAG_LOG_ROWS : 0;
        const size_t last = last_log_page(&b->log);
        const int next = (int)b->log_first + step;
        b->log_first = next < 0 ? 0 : (size_t)next > last ? last : (size_t)next;
        if (keys & (HidNpadButton_Left | HidNpadButton_StickLLeft))
            b->log_column = b->log_column >= 48 ? b->log_column - 48 : 0;
        else if ((keys & (HidNpadButton_Right | HidNpadButton_StickLRight)) &&
                 b->log_column + 48 < b->log.longest_line) b->log_column += 48;
        return true;
    }
    if (up || down) {
        const int step = up ? -1 : 1;
        for (int i = (int)b->diagnostic + step; i >= 0 && i < DIAG_COUNT; i += step) {
            if (!diagnostic_available(&b->options_game, (unsigned)i)) continue;
            b->diagnostic = (unsigned)i;
            b->diagnostic_status = NULL;
            break;
        }
    }
    if ((keys & HidNpadButton_X) && b->diagnostic == DIAG_IMAGE && b->diagnostic_nup[0]) {
        check_diagnostic_source(b);
        return true;
    }
    if (keys & HidNpadButton_A) {
        const Entry *game = &b->options_game;
        if (b->diagnostic == DIAG_IMAGE) {
            char path[512];
            const char *error = "The path to this game image is too long.";
            IzLayeredMetadata lfs_metadata;
            b->diagnostic_ok = false;
            if (diagnostic_image_path(b, game, path)) {
                if (game->switch1 || game->archive) b->diagnostic_ok = check_switch_image(b, game, path, &error);
                else if (game->layered_only) {
                    b->diagnostic_ok = iz_layered_folder(path, &lfs_metadata) && lfs_metadata.title &&
                        (!game->title_id || lfs_metadata.title == game->title_id);
                    error = b->diagnostic_ok ? "LayeredFS game folder and title ID checked." :
                        "The LayeredFS folder is missing, incomplete or belongs to a different title.";
                } else {
                    b->diagnostic_ok = iz_check_game_image(path, game->loose, game->title_id, &error);
                    if (b->diagnostic_ok) error = game->loose ? "RomFS layout and ExeFS headers checked." :
                        "NUP index, total size and executable entry checked.";
                }
            }
            b->diagnostic_status = error;
        } else if (b->diagnostic == DIAG_RECOVERY) retry_previous_recovery(b, self);
        else open_diagnostic_log(b, self, game);
    }
    return true;
}

#include "layered/launch_user.inc"
#include "layered/input.inc"
#include "layered/quick_play.inc"
#include "external_library_ui.inc"

static void open_usb_mod_picker(Browser *b, NetworkTransfer *network) {
    ExternalLibrary *ext = &b->external;
    const uint64_t program = b->layered.home_catalog ? b->layered.home_revision.program : b->layered.id;
    if (!b->layered.data[0] || !program) {
        notice(b, "The mod destination for this game is unavailable.");
        return;
    }
    if (network->active && network->receiver.mods) stop_transfer(network);
    ext->mod_picker = true;
    ext->mod_changed = false;
    ext->mod_focus[0] = 0;
    ext->mod_program = program;
    strcpy(ext->mod_data, b->layered.data);
    strcpy(ext->mod_game, b->layered.name);
    external_open_list(b, IZ_EXTERNAL_USB, "/", NULL);
}


static bool start_switch1(Browser *b, const char *self, const char *path) {
    IzLaunchError *error = &b->launch_error;
    *error = (IzLaunchError){0};
    if (path) snprintf(error->path, sizeof(error->path), "%s", path);
    if (iz_queue_switch1(self, path, error)) {
        remember_launch_focus(b, path);
        return true;
    }
    iz_log_launch_error(self, error);
    b->dialog = DIALOG_LAUNCH_ERROR;
    return false;
}

static bool update_return_snapshot(Browser *b, const char *self, u64 keys) {
    if ((keys & HidNpadButton_B) || (b->return_snapshot_finished && (keys & HidNpadButton_A))) {
        if (b->return_snapshot_finished) b->return_snapshot = (IzReturnSnapshot){0};
        b->dialog = b->return_snapshot_parent;
        return true;
    }
    if (keys & HidNpadButton_A) {
        start_layered_work(b, self, LAYERED_RETURN_SNAPSHOT);
        return true;
    }
    return false;
}

static void launch_with_profile(Browser *b, const char *self) {
    const Entry *game = &b->options_game;
    const Dialog parent = b->dialog;
    const char **status = parent == DIALOG_GAME_LOG ? &b->diagnostic_status : &b->profile_status;
    *status = NULL;
    if (host_blocks_game(b, game)) {
        show_switch2_host_required(b, display_name(game));
        return;
    }
    char path[512];
    if (!join_path(path, view_path(b), game->name)) {
        *status = "Could not open this path.";
        return;
    }
    PselUiSettings picker;
    AccountUid user = {0};
    Result result = pselUiCreate(&picker, PselUiMode_UserSelector);
    if (R_SUCCEEDED(result)) {
        result = pselUiShow(&picker, &user);
        b->profile_picker_returned = true;
    }
    if (R_FAILED(result) || !accountUidIsValid(&user)) {
        *status = "Profile selection canceled or unavailable.";
        return;
    }
    if (!queue_direct(b, self, path, game->title_id, user.uid) && b->dialog == DIALOG_LAUNCH_ERROR)
        b->profile_launch_return = parent;
}

static bool update_game_options(Browser *b, const char *self, u64 keys) {
    const Entry *game = &b->options_game;
    if (keys & HidNpadButton_B) {
        if (b->game_options_tools) {
            show_game_options_page(b, false, GAME_OPTION_TOOLS);
        } else if (b->options_from_layered) {
            b->options_from_layered = false;
            b->dialog = DIALOG_LAYERED;
            if (b->layered_options.refresh_donors) {
                b->layered_options.refresh_donors = false;
                start_layered_work(b, self, LAYERED_DONORS);
            }
        } else b->dialog = b->archive_return ? DIALOG_ARCHIVES : DIALOG_NONE;
        return true;
    }
    if (keys & (grid_up | grid_down)) {
        const int step = keys & grid_up ? -1 : 1;
        for (int i = (int)b->game_option + step; i >= 0 && i < GAME_OPTION_COUNT; i += step) {
            if (!game_option_visible(b, (unsigned)i)) continue;
            b->game_option = (unsigned)i;
            if (i == GAME_OPTION_IZ2S) read_shortcut_status(b);
            return true;
        }
        return false;
    }
    if (!game_option_visible(b, b->game_option)) return false;
    if (b->game_option == GAME_OPTION_IZ2S) return shortcut_options(b, keys);
    if (b->game_option == GAME_OPTION_LAUNCH && keys == HidNpadButton_X && can_try_layered(b)) {
        if (host_blocks_game(b, game)) show_switch2_host_required(b, display_name(game));
        else if (game->nup) open_nup_prepare(b, NUP_INTENT_PLAY);
        else {
            char path[512];
            Entry once = *game;
            once.layered_only = true;
            if (join_path(path, view_path(b), game->name)) open_layered(b, self, path, &once, false);
            else notice(b, "The game path is too long.");
        }
        return true;
    }
    if (!(keys & HidNpadButton_A)) return false;
    switch (b->game_option) {
        case GAME_OPTION_SAVES: open_game_saves(b, self); break;
        case GAME_OPTION_UPDATES:
            if (game->switch1) open_switch_content(b, game);
            else {
                b->nup_dlc_unreadable = !iz_read_game_dlc(self, game->title_id, &b->settings.dlc_enabled);
                b->settings_error = false;
                b->dialog = DIALOG_NUP_ADDONS;
            }
            break;
        case GAME_OPTION_LAUNCH: case GAME_OPTION_MODS:
            if (game->nup) {
                if (host_blocks_game(b, game)) show_switch2_host_required(b, display_name(game));
                else if (b->game_option == GAME_OPTION_MODS) open_nup_prepare(b, NUP_INTENT_MODS);
                else open_nup_play(b, self);
            }
            else if (b->options_from_layered) {
                open_layered_options_editor(b);
                open_selected_layered_section(b, self);
            } else {
                char path[512];
                if (join_path(path, view_path(b), game->name)) open_layered(b, self, path, game, true);
            }
            break;
        case GAME_OPTION_SETTINGS: open_game_settings(b, self); break;
        case GAME_OPTION_TOOLS: show_game_options_page(b, true, GAME_OPTION_STORAGE); break;
        case GAME_OPTION_STORAGE: open_storage(b); break;
        case GAME_OPTION_ARCHIVE: open_sd_parts(b); break;
        case GAME_OPTION_SOURCE_FILES:
            b->content_catalog = false;
            open_archives(b);
            break;
        case GAME_OPTION_DIAGNOSTICS: open_diagnostics(b, true); break;
        case GAME_OPTION_DIRECT_PROFILE: launch_with_profile(b, self); break;
        case GAME_OPTION_BACKUP:
            b->backup_queued = true;
            b->dialog = DIALOG_SAVE_BACKUP;
            break;
        case GAME_OPTION_COMPATIBILITY: b->dialog = DIALOG_CONFIRM_COMPATIBILITY; break;
        case GAME_OPTION_DELETE_IMAGE: b->dialog = DIALOG_DELETE_IMAGE; break;
        case GAME_OPTION_DELETE_ALL_SAVES: b->dialog = DIALOG_DELETE_ALL_SAVES; break;
    }
    return true;
}

static bool update_compatibility_confirmation(Browser *b, const char *self, u64 keys) {
    if (keys & HidNpadButton_B) {
        b->dialog = DIALOG_OPTIONS;
        return true;
    }
    if (!(keys & HidNpadButton_A)) return false;
    char path[512];
    b->dialog = DIALOG_OPTIONS;
    if (join_path(path, view_path(b), b->options_game.name)) b->exit_requested = start_switch1(b, self, path);
    return true;
}

static bool update_archives(Browser *b, Scan *scan, u64 keys) {
    if (keys & HidNpadButton_B) b->dialog = b->content_catalog ? DIALOG_NONE : DIALOG_OPTIONS;
    else if (keys & HidNpadButton_X) scan_begin(b, scan);
    else if (b->archive_count) {
        if (keys & grid_up) b->archive_cursor = iz_archive_inventory_move(b->archive_cursor, b->archive_count, -1);
        else if (keys & grid_down) b->archive_cursor = iz_archive_inventory_move(b->archive_cursor, b->archive_count, 1);
        else if (keys & HidNpadButton_L) b->archive_cursor = iz_archive_inventory_move(b->archive_cursor, b->archive_count, -7);
        else if (keys & HidNpadButton_R) b->archive_cursor = iz_archive_inventory_move(b->archive_cursor, b->archive_count, 7);
        else if ((keys & HidNpadButton_A) && b->content_catalog) {
            const IzArchiveExcluded *excluded;
            const Entry *entry = archive_entry(b, b->archive_cursor, &excluded);
            if (!excluded) {
                open_game_options(b, entry, false);
                b->archive_return = true;
                show_game_options_page(b, false, GAME_OPTION_MODS);
            }
        } else if (keys & (HidNpadButton_A | HidNpadButton_Y)) {
            const IzArchiveExcluded *excluded;
            const Entry *entry = archive_entry(b, b->archive_cursor, &excluded);
            char path[512];
            if (join_path(path, view_path(b), entry->name)) {
                char *slash = strrchr(path, '/');
                if (slash && slash >= path + sizeof sd_root - 2) {
                    if (slash == path + sizeof sd_root - 2) slash[1] = 0;
                    else *slash = 0;
                    strcpy(b->path, path);
                    b->archive_return = false;
                    b->dialog = DIALOG_NONE;
                    switch_view(b, scan, VIEW_FILES);
                }
            }
        }
    }
    return !!keys;
}

static bool poll_archives_scan(Browser *b, Scan *scan, bool first_frame, bool library_idle, u64 keys) {
    return b->dialog == DIALOG_ARCHIVES && !first_frame && !keys && library_idle &&
        b->scroll == b->scroll_to && scan_step(b, scan);
}

static bool update_launch_error(Browser *b, const char *self, u64 keys) {
    if (!(keys & HidNpadButton_B)) {
        if ((keys & HidNpadButton_A) && b->direct_launch_retry) {
            const IzLaunchError failed = b->launch_error;
            const uint64_t profile[] = {b->direct_retry_profile[0], b->direct_retry_profile[1]};
            const bool use_profile = b->direct_retry_has_profile;
            b->dialog = b->profile_launch_return;
            // Keep the original account choice, including the absence of one.
            queue_direct_with_account(b, self, failed.path, failed.title, use_profile ? profile : NULL, 0);
            return true;
        }
        if (keys & HidNpadButton_X) {
            if (b->profile_launch_return == DIALOG_GAME_LOG) {
                b->dialog = DIALOG_GAME_LOG;
                b->profile_launch_return = DIALOG_NONE;
                b->direct_launch_retry = false;
                return true;
            }
            b->direct_error_log = true;
            b->diagnostic = DIAG_LAUNCH_LOG;
            b->diagnostic_nup[0] = 0;
            b->dialog = DIALOG_DIAGNOSTICS;
            open_diagnostic_log(b, self, &b->options_game);
            return true;
        }
    }
    if (!(keys & (HidNpadButton_A | HidNpadButton_B))) return false;
    b->dialog = b->profile_launch_return ? b->profile_launch_return :
        b->layered_options.active ? DIALOG_LAYERED :
        b->options_from_layered ? DIALOG_OPTIONS : DIALOG_NONE;
    b->profile_launch_return = DIALOG_NONE;
    b->direct_launch_retry = false;
    return true;
}

static bool update_dialog(Browser *b, Scan *scan, NetworkTransfer *network, const char *self, u64 keys) {
    if (b->dialog == DIALOG_EXTERNAL_SOURCES || b->dialog == DIALOG_EXTERNAL_GAMES) {
        const bool changed = update_external_library(b, scan, self, keys);
        if (b->external.mod_return) {
            b->external.mod_return = false;
            iz_layered_back(&b->layered);
            if (b->external.mod_changed) {
                strcpy(b->layered.mod_zip, b->external.mod_focus);
                start_layered_work(b, self, LAYERED_MOD_REFRESH);
            }
        }
        return changed;
    }
    if (b->dialog == DIALOG_ARCHIVES) return update_archives(b, scan, keys);
    if (b->dialog == DIALOG_RETURN_SNAPSHOT) return update_return_snapshot(b, self, keys);
    if (b->dialog == DIALOG_HOST_REQUIRED) {
        if (!(keys & (HidNpadButton_A | HidNpadButton_B))) return false;
        b->dialog = b->host_dialog_return;
        return true;
    }
    if (b->dialog == DIALOG_LAYERED_WAIT)
        return update_layered_work(b, self, keys);
    if (b->dialog == DIALOG_LAYERED) {
        if (!(keys & HidNpadButton_B) && (keys & HidNpadButton_R) && b->layered.screen == IZ_LFS_SAVED_DATA &&
            b->game_option == GAME_OPTION_SAVES && b->layered_parent == DIALOG_OPTIONS && !b->layered_options.active) {
            open_saves(b);
            return true;
        }
        const bool changed = update_layered(b, self, keys);
        if (b->mod_usb_requested) {
            b->mod_usb_requested = false;
            open_usb_mod_picker(b, network);
            return true;
        }
        if (b->mod_transfer_requested) {
            b->mod_transfer_requested = false;
            if (!start_transfer(network, b, self, true))
                notice(b, "Could not start Transfer. Check Wi-Fi and the SD card.");
            return true;
        }
        return changed;
    }
    if (b->dialog == DIALOG_NUP_PREPARE)
        return update_nup_prepare(b, scan, self, keys);
    if (b->dialog == DIALOG_NUP_PLAY)
        return update_nup_play(b, self, keys);
    if (b->dialog == DIALOG_DIAGNOSTICS || b->dialog == DIALOG_GAME_LOG)
        return update_diagnostics(b, self, keys);
    if (b->dialog == DIALOG_LAUNCH_ERROR && keys == HidNpadButton_Y && can_retry_layered(b)) {
        retry_layered(b, self);
        return true;
    }
    if (b->dialog == DIALOG_LAUNCH_ERROR)
        return update_launch_error(b, self, keys);
    if (b->dialog == DIALOG_SAVE_BACKUP) {
        if (b->backup_queued) {
            b->backup_queued = false;
            b->layered_work.entry = b->options_game;
            start_layered_work(b, self, LAYERED_DIRECT_BACKUP);
        } else if (keys & (HidNpadButton_A | HidNpadButton_B)) b->dialog = DIALOG_OPTIONS;
        else return false;
        return true;
    }
    if (b->dialog == DIALOG_CANCEL_TRANSFER) {
        if (keys & HidNpadButton_B) b->dialog = DIALOG_TRANSFER;
        else if (keys & HidNpadButton_A) {
            iz_transfer_request(&network->receiver, b->cancel_transfer_job, IZ_TRANSFER_CANCEL);
            b->dialog = DIALOG_TRANSFER;
        }
        return b->dialog == DIALOG_TRANSFER;
    }
    if (b->dialog == DIALOG_TRANSFER) {
        if ((keys & (HidNpadButton_Up | HidNpadButton_StickLUp)) && b->transfer_queue_page) {
            --b->transfer_queue_page; return true;
        }
        if ((keys & (HidNpadButton_Down | HidNpadButton_StickLDown)) &&
            (b->transfer_queue_page + 1) * 3 < b->transfer_queue.count) {
            ++b->transfer_queue_page; return true;
        }
        if (b->transfer_mods && (keys & (HidNpadButton_A | HidNpadButton_B | HidNpadButton_L))) {
            stop_transfer(network);
            b->dialog = DIALOG_LAYERED;
            start_layered_work(b, self, b->layered.home_catalog ? LAYERED_HOME_PACKS : LAYERED_MOD_SETS);
            return true;
        }
        if (keys & HidNpadButton_L) {
            stop_transfer(network);
            b->transfer_status = IZ_TRANSFER_READY;
            b->dialog = DIALOG_NONE;
            return true;
        }
        if (keys & HidNpadButton_B) {
            b->dialog = DIALOG_NONE;
            return true;
        }
        if ((keys & HidNpadButton_Y) && b->transfer_job) {
            b->cancel_transfer_job = b->transfer_job;
            strcpy(b->cancel_transfer_name, b->transfer_name);
            b->dialog = DIALOG_CANCEL_TRANSFER;
            return true;
        }
        if ((keys & HidNpadButton_X) && b->transfer_status == IZ_TRANSFER_RECEIVING)
            iz_transfer_request(&network->receiver, b->transfer_job, IZ_TRANSFER_PAUSE);
        else if ((keys & HidNpadButton_R) && b->transfer_status != IZ_TRANSFER_RECEIVING &&
                 b->transfer_pending > 1)
            iz_transfer_request(&network->receiver, b->transfer_job, IZ_TRANSFER_NEXT);
        return false;
    }

    if (b->dialog == DIALOG_STORAGE) return update_storage(b, self, keys);
    if (b->dialog == DIALOG_SD_PARTS) return update_sd_parts(b, scan, keys);
    if (b->dialog == DIALOG_SAVE_HISTORY) {
        const bool changed = update_save_history(b, self, keys);
        if (b->dialog == DIALOG_SWITCH_SAVES) return_from_recovery_tool(b);
        return changed;
    }
    if (!keys) return false;
    if (b->dialog == DIALOG_DIRECT_SLOT) {
        if (b->switch_saves_loading) return false;
        if (keys & HidNpadButton_B) b->dialog = DIALOG_SWITCH_SAVES;
        else if ((keys & grid_up) && b->direct_cursor > 1) --b->direct_cursor;
        else if ((keys & grid_down) && b->direct_cursor < 9) ++b->direct_cursor;
        else if (keys & HidNpadButton_A) {
            b->direct_select = b->direct_cursor;
            b->switch_saves_loading = true;
        }
        return true;
    }
    if (b->dialog == DIALOG_SWITCH_SAVES) {
        if (keys & HidNpadButton_B) {
            cancel_save_slots(b);
            b->switch_saves_loading = b->switch_saves_active = false;
            b->dialog = DIALOG_OPTIONS;
        } else if ((keys & HidNpadButton_R) && b->options_game.nup) {
            cancel_save_slots(b);
            b->switch_saves_loading = b->switch_saves_active = false;
            b->dialog = DIALOG_OPTIONS;
            open_nup_layered_saves(b, self);
        } else if ((keys & HidNpadButton_Y) && !b->switch_saves_loading && b->direct_slot) {
            b->direct_cursor = b->direct_slot;
            b->dialog = DIALOG_DIRECT_SLOT;
        } else if (keys & HidNpadButton_X) {
            cancel_save_slots(b);
            if (b->switch_save_count) strcpy(b->switch_save_focus, b->switch_saves[b->switch_save_cursor].path);
            b->switch_save_count = b->switch_save_cursor = 0;
            b->switch_saves_loading = true;
            open_save_history(b, self);
        } else if ((keys & grid_up) && b->switch_save_cursor) --b->switch_save_cursor;
        else if ((keys & grid_down) && b->switch_save_cursor + 1 < b->switch_save_count) ++b->switch_save_cursor;
        else if ((keys & HidNpadButton_A) && b->switch_save_count) {
            strcpy(b->save_root, b->switch_saves[b->switch_save_cursor].path);
            strcpy(b->save_path, b->save_root);
            b->dialog = DIALOG_NONE;
            switch_view(b, scan, VIEW_SAVES);
        }
        return true;
    }
    if (b->dialog == DIALOG_SWITCH_CONTENT) {
        if (keys & HidNpadButton_B) b->dialog = b->content_return;
        else if ((keys & HidNpadButton_A) && b->switch_update_toggle)
            start_layered_work(b, self, LAYERED_UPDATE_CHANGE);
        else if (keys & HidNpadButton_X) start_layered_work(b, self, LAYERED_UPDATE_READ);
        return keys != 0;
    }
    if (b->dialog == DIALOG_GLOBAL_SETTINGS || b->dialog == DIALOG_GLOBAL_LANGUAGE ||
        b->dialog == DIALOG_CONFIRM_GLOBAL) {
        if (b->dialog == DIALOG_GLOBAL_SETTINGS && b->global_setting == GLOBAL_HOME_MODS && (keys & HidNpadButton_A))
            open_home_catalog(b, self);
        else update_global_settings(b, keys);
        return true;
    }
    if (b->dialog >= DIALOG_SETTINGS && b->dialog <= DIALOG_CONFIRM_SETTINGS) {
        update_game_settings(b, self, keys);
        return true;
    }
    if (b->dialog == DIALOG_NUP_ADDONS) {
        if (keys & HidNpadButton_B) b->dialog = DIALOG_OPTIONS;
        else if ((keys & HidNpadButton_A) && b->nup_dlc_unreadable)
            b->nup_dlc_unreadable = !iz_read_game_dlc(self, b->options_game.title_id, &b->settings.dlc_enabled);
        else if (keys & HidNpadButton_A) {
            const bool enabled = !b->settings.dlc_enabled;
            b->settings_error = !iz_set_game_dlc(self, b->options_game.title_id, enabled);
            if (!b->settings_error) b->settings.dlc_enabled = enabled;
        }
        return keys != 0;
    }
    if (b->dialog == DIALOG_OPTIONS) return update_game_options(b, self, keys);
    if (b->dialog == DIALOG_CONFIRM_COMPATIBILITY) return update_compatibility_confirmation(b, self, keys);
    if (b->dialog == DIALOG_DELETE_IMAGE || b->dialog == DIALOG_DELETE_ALL_SAVES) {
        if (keys & HidNpadButton_B) b->dialog = DIALOG_OPTIONS;
        else if (keys & HidNpadButton_A) {
            if (b->dialog == DIALOG_DELETE_IMAGE) delete_game_image(b, scan);
            else delete_all_saves(b, self);
        }
        return true;
    }
    if (keys & HidNpadButton_B) {
        b->dialog = DIALOG_NONE;
        return true;
    }
    if (b->dialog == DIALOG_DELETE) {
        if (keys & HidNpadButton_A) delete_save(b, scan);
        return true;
    }
    return false;
}

static void back(Browser *b, Scan *scan) {
    if (b->view == VIEW_LIBRARY) {
        switch_view(b, scan, VIEW_FILES);
        return;
    }
    const bool saves = b->view == VIEW_SAVES;
    char *path = saves ? b->save_path : b->path;
    if (!strcmp(path, saves ? b->save_root : sd_root)) {
        if (saves && b->switch_saves_active) {
            switch_view(b, scan, b->save_return_view);
            b->dialog = DIALOG_SWITCH_SAVES;
            return;
        }
        switch_view(b, scan, saves ? b->save_return_view : VIEW_LIBRARY);
        if (saves) b->dialog = DIALOG_OPTIONS;
        return;
    }
    char *end = strrchr(path, '/');
    if (end == path + 5) end[1] = 0;
    else *end = 0;
    notice(b, NULL);
    scan_begin(b, scan);
}

static bool open_entry(Browser *b, Scan *scan, const char *self) {
    if (!b->count) return true;
    const Entry *entry = &b->items[b->selected];
    const bool saves = b->view == VIEW_SAVES;
    if (saves && !entry->directory) return true;
    if (!saves) {
        // A new library/file selection must not inherit another game's dialogs.
        b->options_from_layered = b->layered_options.active = false;
        b->profile_launch_return = DIALOG_NONE;
    }
    char path[512];
    const bool joined = saves ? iz_save_child_path(b->save_root, b->save_path, entry->name,
                                                  b->switch_saves_active, path, sizeof(path)) :
        join_path(path, view_path(b), entry->name);
    if (!joined) notice(b, "Could not open this path.");
    else if (entry->directory) {
        strcpy(saves ? b->save_path : b->path, path);
        notice(b, NULL);
        scan_begin(b, scan);
    } else if (host_blocks_game(b, entry)) {
        show_switch2_host_required(b, display_name(entry));
    } else if (!entry->incomplete && (entry->switch1 || (!entry->needs_exefs &&
               (entry->loose || entry->nup || entry->archive)))) {
        if (b->scanning && !saves) invalidate_library_scan(scan->coordinator);
        if (entry->nup) {
            bool layered = false;
            if (entry->title_id && !iz_read_game_layered_launch(self, entry->title_id, &layered)) {
                notice(b, "Could not read the saved launch method. Check microSD and try again.");
                return true;
            }
            if (!layered) return !queue_direct(b, self, path, entry->title_id, NULL);
            b->options_game = *entry;
            open_nup_prepare(b, NUP_INTENT_PLAY);
            return true;
        }
        open_layered(b, self, path, entry, false);
        return !b->exit_requested;
    } else if (entry->needs_exefs || entry->incomplete) {
        IzLaunchError *error = &b->launch_error;
        *error = (IzLaunchError){.title = entry->title_id};
        strcpy(error->path, path);
        if (entry->incomplete && (entry->switch1 || entry->archive)) {
            error->stage = "Open Switch archive";
            error->reason = "Keep all parts of the archive together and check their numbering.";
        } else if (entry->needs_exefs) {
            error->stage = "ExeFS";
            error->reason = "This game needs its original files in the exefs folder.";
        } else if (entry->incomplete) {
            error->stage = "Open NUP";
            error->reason = NUP_INCOMPLETE_MESSAGE;
        }
        iz_log_launch_error(self, error);
        b->dialog = DIALOG_LAUNCH_ERROR;
    } else notice(b, "Select a complete game dump to launch.");
    return true;
}

static bool browse(Browser *b, Scan *scan, const char *self, u64 keys) {
    if (library_game(b) && (keys & (HidNpadButton_A | HidNpadButton_Y | HidNpadButton_Minus)))
        b->launch_focus.path[0] = 0;
    if (keys & HidNpadButton_B) back(b, scan);
    else if (keys & HidNpadButton_Minus) {
        if (b->view == VIEW_SAVES) {
            if (!b->switch_saves_active) {
                switch_view(b, scan, b->save_return_view);
                b->dialog = DIALOG_OPTIONS;
            }
        } else if (b->view == VIEW_LIBRARY) {
            b->dialog = DIALOG_EXTERNAL_SOURCES;
        } else switch_view(b, scan, VIEW_LIBRARY);
    } else if (keys & HidNpadButton_Y) {
        if (library_game(b) || (b->view == VIEW_FILES && b->count && b->items[b->selected].switch1)) {
            open_game_options(b, &b->items[b->selected], false);
        } else if (b->view == VIEW_LIBRARY) {
            open_diagnostics(b, false);
        } else if (b->view == VIEW_SAVES && b->count) {
            b->dialog = DIALOG_DELETE;
        } else if (b->view == VIEW_FILES) {
            b->show_all = !b->show_all;
            notice(b, NULL);
            scan_begin(b, scan);
        }
    } else if (keys & HidNpadButton_X) {
        notice(b, NULL);
        scan_begin(b, scan);
    } else if (keys & HidNpadButton_A) {
        return open_entry(b, scan, self);
    } else {
        const u64 left = HidNpadButton_Left | HidNpadButton_StickLLeft;
        const u64 right = HidNpadButton_Right | HidNpadButton_StickLRight;
        if (b->view == VIEW_LIBRARY) {
            if (keys & HidNpadButton_L) move_game(b, 0, -GAME_ROWS);
            else if (keys & HidNpadButton_R) move_game(b, 0, GAME_ROWS);
            else if (keys & grid_up) move_game(b, 0, -1);
            else if (keys & grid_down) move_game(b, 0, 1);
            else if (keys & left) move_game(b, -1, 0);
            else if (keys & right) move_game(b, 1, 0);
        } else {
            if (keys & HidNpadButton_L) move(b, -FILE_PAGE);
            else if (keys & HidNpadButton_R) move(b, FILE_PAGE);
            else if (keys & grid_up) move(b, -1);
            else if (keys & grid_down) move(b, 1);
        }
    }
    return true;
}

#include "library_performance.h"
#include "frame_copy.h"
#include "frame_present.inc"
#include "launcher_return.inc"

#include "shortcut_start.inc"

int iz_browser(const char *self, const IzLaunchError *error, const char *shortcut_id) {
    const char *return_menu = launcher_return_target();
    bool return_to_launcher = false;
    u64 console_language = 0;
    if (R_SUCCEEDED(setInitialize())) {
        if (R_FAILED(setGetLanguageCode(&console_language))) console_language = 0;
        setExit();
    }
    ui_set_console_language(console_language);
    (void)iz_app_data_prepare(self);
    Browser b = {.path = "sdmc:/", .view = VIEW_LIBRARY, .self = self};
    b.iz2s_menu = launcher_is_iz2s(return_menu);
    b.original_global_settings.progress_screens = iz_layered_progress_screens();
    b.host_program_id = lfs_host_title();
    b.host_platform = iz_program_platform(b.host_program_id);
    if (error) {
        b.launch_error = *error;
        b.dialog = DIALOG_LAUNCH_ERROR;
    }
    lfs_support(&b.layered.support);
    b.quick_layered = b.host_platform == IZ_HOST_SWITCH2 && b.layered.support.usable;
    iz_layered_log_support(self, &b.layered.support);
    pixels = malloc((size_t)WIDTH * HEIGHT * sizeof(*pixels));
    if (!pixels) return 1;
    uint32_t *scratch = pixels;
    Framebuffer fb;
    int width = WIDTH, height = HEIGHT;
    Result result = framebufferCreate(&fb, nwindowGetDefault(), width, height,
                                      PIXEL_FORMAT_RGBA_8888, 2);
    if (R_FAILED(result)) {
        width = 1280;
        height = 720;
        result = framebufferCreate(&fb, nwindowGetDefault(), width, height, PIXEL_FORMAT_RGBA_8888, 2);
    }
    if (R_SUCCEEDED(result)) {
        result = framebufferMakeLinear(&fb);
        if (R_FAILED(result)) framebufferClose(&fb);
    }
    if (R_FAILED(result)) {
        free(b.items);
        free(pixels);
        return (int)result;
    }
    ShortcutStart shortcut = {0};
    b.shortcut_launch = !error && begin_shortcut(&b, &shortcut, shortcut_id);
    if (!b.shortcut_launch) read_brand(&b, width != WIDTH);
    uint16_t screen_x[WIDTH];
    if (width != WIDTH)
        for (int x = 0; x < width; ++x) screen_x[x] = (uint16_t)(x * WIDTH / width);
    if (!b.shortcut_launch) iz_find_import_keys(self, b.switch_keys, sizeof b.switch_keys);
    if (iz_library_cache_open(self, b.cache_dir) && !b.shortcut_launch) {
        iz_library_focus_read(b.cache_dir, &b.launch_focus);
        load_library_cache(&b);
    }
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    LibraryScanWork library_scan = {0};
    Scan scan = {.coordinator = &library_scan};
    NetworkTransfer network = {0};
    NavigationRepeat repeat = {0};
    NavigationPage previous_page = navigation_page(&b);
    uint64_t resume_library_io = 0;
#ifdef IZ_BRERUN_TEST_INSTALL
    IzNavigationTimes timings = {0};
    uint64_t pending_navigation = 0, last_grid_poll = 0;
    bool last_grid_moving = false;
#endif
    FramePresenter frame = {.fb=&fb, .width=width, .height=height, .scratch=scratch, .screen_x=screen_x};
#ifdef IZ_BRERUN_TEST_INSTALL
    frame.times = &timings;
#endif
    start_presenter(&frame);
    bool dirty = true, go = true, controls_ready = false, first_frame = true;
    bool initial_scan = true;
    if ((b.layered.support.usable && lfs_in_place()) || iz_return_pending() || lfs_language_pending())
        start_layered_work(&b, self, LAYERED_RESTORE);
    else if (!b.layered.support.usable && lfs_in_place())
        recovery_interrupted(&b, self, ui_label("The previous donor needs recovery. Open BreRun with LayeredFS available."));
    else if (b.layered.support.usable && (b.layered.return_donor = iz_return_find()))
        start_layered_work(&b, self, LAYERED_RETURN_CHOICES);
    while (go && appletMainLoop()) {
#ifdef IZ_BRERUN_TEST_INSTALL
        const uint64_t poll_start = armTicksToNs(armGetSystemTick());
#endif
        padUpdate(&pad);
        const u64 held = padGetButtons(&pad);
        const bool input_ready = controls_ready;
        const u64 pressed = menu_buttons(&controls_ready, held, padGetButtonsDown(&pad));
        const uint64_t now = armTicksToNs(armGetSystemTick());
        const bool in_grid = !b.shortcut_launch && b.dialog == DIALOG_NONE && library_game(&b);
        const NavigationPage page = navigation_page(&b);
        u64 keys = page_buttons(&repeat, &previous_page, page, input_ready, held, pressed,
                                padGetStickPos(&pad,0), padGetStickPos(&pad,1), now);
        const u64 navigation = HidNpadButton_AnyLeft | HidNpadButton_AnyRight | HidNpadButton_AnyUp |
            HidNpadButton_AnyDown | HidNpadButton_L | HidNpadButton_R;
#ifdef IZ_BRERUN_TEST_INSTALL
        const bool navigation_input = b.dialog == DIALOG_NONE && library_game(&b) && (keys & navigation);
        const size_t selection_before = b.selected;
        const bool moving = in_grid && (navigation_input || (held & navigation) || repeat.direction);
        if (in_grid && last_grid_poll && (moving || last_grid_moving))
            iz_frame_sample(&timings.controller_poll, poll_start - last_grid_poll);
        last_grid_poll = in_grid ? poll_start : 0;
        last_grid_moving = moving;
#endif
        const bool directional_input = in_grid && (keys & navigation);
        const bool library_idle = !library_game(&b) || (!directional_input && now >= resume_library_io);
        if (b.shortcut_launch) {
            if (advance_shortcut(&b, &scan, &network, &shortcut, keys, first_frame)) dirty = true;
            if (b.profile_picker_returned) {
                controls_ready = b.profile_picker_returned = false;
                repeat = (NavigationRepeat){0};
            }
            if (b.exit_requested) {
                return_to_launcher = b.settings_exit;
                break;
            }
            if (!b.shortcut_launch) {
                controls_ready = b.profile_picker_returned = false;
                repeat = (NavigationRepeat){0};
                read_brand(&b, width != WIDTH);
                if (!b.switch_keys[0]) iz_find_import_keys(self, b.switch_keys, sizeof b.switch_keys);
                if (!b.count) load_library_cache(&b);
                dirty = true;
            }
            goto present;
        }
        if (keys == HidNpadButton_Plus && b.dialog < DIALOG_LAYERED &&
            !(b.dialog == DIALOG_SAVE_BACKUP && b.backup_queued)) {
            if (b.dialog != DIALOG_CONFIRM_SETTINGS) {
                if (b.dialog < DIALOG_SETTINGS || b.dialog > DIALOG_LANGUAGE || !settings_dirty(&b)) {
                    return_to_launcher = true;
                    break;
                }
                confirm_game_settings(&b, true);
                dirty = true;
            }
            keys = 0;
        }
        if ((!in_grid || library_idle) && poll_transfer(&network, &b)) dirty = true;
        if (!keys && library_idle && b.transfer_refresh && b.dialog == DIALOG_NONE &&
            b.view != VIEW_SAVES && (!b.scanning || b.view == VIEW_LIBRARY)) {
            b.transfer_refresh = false;
            scan_begin(&b, &scan);
            dirty = true;
        }
        if (poll_archives_scan(&b, &scan, first_frame, library_idle, keys)) dirty = true;
        if (b.dialog != DIALOG_NONE) {
            if (update_dialog(&b, &scan, &network, self, keys)) dirty = true;
        } else if ((keys & HidNpadButton_StickL) && b.view == VIEW_LIBRARY) {
            if (open_game_content(&b)) dirty = true;
        } else if (keys & HidNpadButton_StickR) {
            open_global_settings(&b);
            dirty = true;
        } else if ((keys & HidNpadButton_ZR) && b.view != VIEW_SAVES) {
            if (!start_transfer(&network, &b, self, false))
                notice(&b, "Could not start Transfer. Check Wi-Fi and the SD card.");
            dirty = true;
        } else if ((keys & HidNpadButton_ZL) && open_pending_recovery(&b)) {
            dirty = true;
        } else if (keys == HidNpadButton_ZL && library_game(&b) && quick_layered_game(&b, &b.items[b.selected])) {
            if (!b.card_ready) notice(&b, "Reading launch settings. Try again in a moment.");
            else if (!b.card_details.direct) notice(&b, "Press A to launch with the saved settings.");
            else try_layered_once(&b, self, &b.items[b.selected]);
            dirty = true;
        } else if ((keys & HidNpadButton_ZL) && library_game(&b) && b.items[b.selected].title_id && !b.items[b.selected].switch1) {
            open_game_options(&b, &b.items[b.selected], false);
            b.game_option = b.options_game.nup ? GAME_OPTION_LAUNCH : GAME_OPTION_SETTINGS;
            open_game_settings(&b, self);
            b.dialog = DIALOG_ROOM;
            dirty = true;
        } else {
            if (!first_frame && !keys && library_idle && b.scroll == b.scroll_to && scan_step(&b, &scan)) dirty = true;
            if (go && b.view == VIEW_LIBRARY && !b.scanning && b.library_scan_complete &&
                b.shortcuts_refresh_pending && !keys) {
                b.shortcuts_refresh_pending = false;
                if (b.iz2s_menu) refresh_shortcuts(&b);
            }
            if (keys) {
                const bool moving = in_grid && !(keys & ~navigation);
                const size_t previous = b.selected;
                go = browse(&b, &scan, self, keys);
                if (directional_input && b.selected != previous) resume_library_io = now + IZ_CARD_SETTLE_NS;
                if (!moving || b.selected != previous) dirty = true;
            }
        }
        if (b.profile_picker_returned) {
            b.profile_picker_returned = false;
            controls_ready = false;
            repeat = (NavigationRepeat){0};
        }
        if (b.exit_requested) {
            return_to_launcher = b.settings_exit;
            break;
        }
        if (poll_external_library(&b, self)) dirty = true;
        if (b.external.installed_game[0]) {
            b.dialog = DIALOG_NONE;
            b.external.sd_changed = false;
            switch_view(&b, &scan, VIEW_LIBRARY);
            const size_t prefix = sizeof sd_root - 1;
            const size_t length = strnlen(b.external.installed_game, sizeof b.external.installed_game);
            b.restore_game = length > prefix && length < sizeof b.external.installed_game &&
                length - prefix < sizeof b.return_game && !memcmp(b.external.installed_game, sd_root, prefix);
            if (b.restore_game)
                memcpy(b.return_game, b.external.installed_game + prefix, length - prefix + 1);
            else b.return_game[0] = 0;
            b.external.installed_game[0] = 0;
            notice(&b, "RomFS ready on microSD.");
            dirty = true;
        }
        if ((b.slot_reader || b.switch_saves_loading) && poll_save_slots(&b)) dirty = true;
        if (poll_modfiles_reader(&b.mod_files)) dirty = true;
        if (update_grid_scroll(&b, now)) dirty = true;
        if (update_game_card(&b, self, now, library_idle)) dirty = true;
        if (go && !keys && !b.scanning && !b.shortcut_launch && b.iz2s_menu &&
            b.library_scan_complete && b.view == VIEW_LIBRARY &&
            ((b.dialog == DIALOG_NONE && library_idle) || b.dialog == DIALOG_OPTIONS))
            publish_next_card(&b, self);
        if (!first_frame && go && b.dialog == DIALOG_NONE) {
            const bool warm = library_idle && b.scroll == b.scroll_to && now >= resume_library_io + 500000000;
            if (load_next_cover(&b, warm)) dirty = true;
        }
#ifdef IZ_BRERUN_TEST_INSTALL
        if (navigation_input && b.dialog == DIALOG_NONE && selection_before != b.selected) {
            if (pending_navigation) ++timings.superseded;
            pending_navigation = now;
        }
        if (pending_navigation && (b.dialog != DIALOG_NONE || !library_game(&b))) {
            ++timings.undrawn;
            pending_navigation = 0;
        }
#endif
present:
        if (go && dirty && frame_available(&frame)) {
            pixels = frame_direct(&frame) ? (uint32_t *)frame.output : scratch;
#ifdef IZ_BRERUN_TEST_INSTALL
            frame.input = pending_navigation;
            pending_navigation = 0;
            if (frame.input) frame.drawing = armTicksToNs(armGetSystemTick());
#endif
            frame.brand = b.shortcut_launch ? draw_shortcut_start(&b, &shortcut) : draw(&b);
#ifdef IZ_BRERUN_TEST_INSTALL
            if (frame.input) frame.drawn = armTicksToNs(armGetSystemTick());
#endif
            pixels = scratch;
            submit_frame(&frame);
            dirty = false;
            first_frame = false;
        } else if (go) {
            const bool awaiting_art = (b.cached_covers.busy && b.cached_covers.count) || (b.cover_worker.busy && !b.cover_worker.warm);
            const int idle_wait_ns = page.axes ? 8000000 : 16000000;
            const bool moving = page.axes && repeat.direction && !repeat.blocked;
            const int poll_ns = dirty || moving || (in_grid && (!library_idle || awaiting_art)) ? 4000000 : idle_wait_ns;
            wait_for_next_poll(&frame, dirty, poll_ns);
        }
        if (!b.shortcut_launch && !first_frame && initial_scan && b.dialog != DIALOG_LAYERED_WAIT) {
            initial_scan = false;
            start_card_reader(&b.card);
            if (!b.library_scan_complete) scan_begin(&b, &scan);
            dirty = true;
        }
    }
    stop_modfiles_reader(&b.mod_files);
    stop_presenter(&frame);
    cover_clear(&shortcut.icon);
#ifdef IZ_BRERUN_TEST_INSTALL
    if (pending_navigation) ++timings.undrawn;
#endif
    external_close(&b.external);
    if (b.slot_reader) { cancel_save_slots(&b); close_save_reader(&b); }
    stop_library_scan(&b, &library_scan);
    stop_cached_covers(&b.cached_covers);
    stop_cover_worker(&b.cover_worker);
    card_worker_join(&b.card);
    free(b.detail_list);
#ifdef IZ_BRERUN_TEST_INSTALL
    iz_navigation_report(&timings,self);
#endif
    if (b.layered_work.active) {
        if (b.layered_work.action == LAYERED_LAUNCH)
            atomic_store(&b.layered_work.user_state, LFS_USER_CLOSED);
        if (b.layered_work.action == LAYERED_BUILD_IMAGE || b.layered_work.action == LAYERED_EXTERNAL_CHECK ||
            b.layered_work.action == LAYERED_DELETE_DUPLICATES) atomic_store(&b.layered_work.stop_preparing,true);
        join_layered_work(&b.layered_work);
        if (b.layered_work.action == LAYERED_LAUNCH && b.layered_work.result == 0) b.layered_exit = true;
    }
    if (b.dialog == DIALOG_LAYERED && b.layered.screen == IZ_LFS_EXTRACTING) {
        iz_layered_stop_unpack(&b.layered);
        appletSetAutoSleepDisabled(false);
    }
    // A save task can invalidate the History reader while refreshing its list.
    stop_history_reader(&b.history_reader);
    if (b.nup_checking || b.nup_starting || b.nup_retiring) {
        atomic_store(&b.nup_stop, true);
        threadWaitForExit(&b.nup_thread);
        threadClose(&b.nup_thread);
        if (b.nup_starting && !b.nup_message[0]) iz_layered_stop();
    }
    if (b.nup_running) {
        iz_layered_stop();
        appletSetAutoSleepDisabled(false);
    }
    stop_transfer(&network);
    scan_stop(&scan);
    free(scan.parked_library);
    clear_covers(&b);
    cover_clear(&b.brand);
    if (b.storage_verifying) storage_join_worker(&b, true);
    sd_parts_join_worker(&b, true);
    iz_save_history_free(&b.history);
    iz_save_profiles_free(&b.history_profiles);
    free(b.log.text);
    free(b.tiles);
    free(b.duplicates);
    free(b.archive_indices);
    free(b.archive_excluded);
    framebufferClose(&fb);
    free(b.items);
    free(pixels);
    if (b.layered_exit) svcExitProcess();
    if (return_to_launcher) launcher_return(self, return_menu);
    return 0;
}
#else
int main(int argc, char **argv) {
    const char *preview_lang = getenv("NXBR_PREVIEW_LANGUAGE");
    ui_set_console_language(preview_lang && !strcmp(preview_lang, "ru") ? 0x7572 : 0);
    Entry rows[] = {
        {.name = "Games/Pokemon Pokopia.nup", .title = "Pokémon Pokopia", .title_id = 0x0400a3a01ee4c000,
         .nup = true, .bytes = UINT64_C(7021211961)},
        {.name = "Games/Fast Fusion.nup", .title = "Fast Fusion", .title_id = 0x040041e0212ae000,
         .nup = true, .bytes = UINT64_C(3636134247)},
        {.name = "Games/the-legend-of-zelda-ocar", .title = "The Legend of Zelda Ocarina of Time",
         .title_id = 0x04004860224dec00, .bytes = UINT64_C(26251385180), .loose = true},
        {.name = "Games/Switch1/Castle Crashers.nsz", .title = "Castle Crashers",
         .title_id = 0x010001300d14a000, .bytes = UINT64_C(191491209), .switch1 = true}
    };
    Browser browser = {.items = rows, .count = sizeof(rows) / sizeof(*rows), .view = VIEW_LIBRARY};
    browser.card_details = iz_direct_card();
    browser.card_ready = true;
    read_brand(&browser, false);
    for (size_t i = 0; i < browser.count && i + 1 < (size_t)argc; ++i) {
        CoverSlot *slot = &browser.covers[i];
        strcpy(slot->name, rows[i].name);
        slot->used = cover_read_file(&slot->image, argv[i + 1]);
        slot->revision = ++browser.next_cover;
    }
    pixels = malloc((size_t)WIDTH * HEIGHT * sizeof(*pixels));
    if (!pixels) return 1;
    draw(&browser);
    printf("P6\n%d %d\n255\n", WIDTH, HEIGHT);
    for (size_t i = 0; i < (size_t)WIDTH * HEIGHT; ++i) {
        const unsigned char rgb[] = {pixels[i], pixels[i] >> 8, pixels[i] >> 16};
        fwrite(rgb, 1, sizeof(rgb), stdout);
    }
    free(browser.tiles);
    free(pixels);
    clear_covers(&browser);
    cover_clear(&browser.brand);
    return 0;
}
#endif
