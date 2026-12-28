#ifndef IZ_LAYERED_SESSION_H
#define IZ_LAYERED_SESSION_H

#include "bridge.h"
#include "work_clock.h"
#include "donor_fit.h"
BrDonorReading lfs_measure_donor(int kind, uint64_t game, uint64_t title, int refresh);
#include "edit_state.h"
#include "../external_browser_backend.h"
#include "modsets.h"
#include "prepared_romfs.h"
#include "modimport.h"
#include "home_resources.h"
#include "home_catalog.h"
#include "patch_catalog.h"
#include "file_return.h"
#include "preparation_space.h"

enum { IZ_LAYERED_CHOICES = 512, IZ_LAYERED_ARCHIVE_TITLES = 32, IZ_LAYERED_HISTORY = 12 };
#define IZ_LAYERED_STATUS_LOG "layered-status.txt"
#define IZ_LAYERED_PREPARE_LOG "layered-prepare.log"
#define IZ_LAYERED_TIMING_LOG "layered-timing.log"
#define IZ_LAYERED_DONORS_LOG "layered-donors.txt"
enum {
    IZ_LAYERED_START_ROW, IZ_LAYERED_METHOD_ROW, IZ_LAYERED_DONOR_ROW, IZ_LAYERED_SAVED_DATA_ROW,
    IZ_LAYERED_SLOT_ROW, IZ_LAYERED_SD_ROW, IZ_LAYERED_SELF_SLOT_ROW, IZ_LAYERED_IMPORT_ROW,
    IZ_LAYERED_MODS_ROW, IZ_LAYERED_KEEP_ROW, IZ_LAYERED_ASK_ROW, IZ_LAYERED_SELF_ROW,
    IZ_LAYERED_STANDIN_ROW, IZ_LAYERED_PATCHES_ROW, IZ_LAYERED_ROMFS_ROW, IZ_LAYERED_GPU_ROW,
    IZ_LAYERED_NGC_ROW, IZ_LAYERED_ROWS
};
typedef enum {
    IZ_LFS_SETTINGS, IZ_LFS_DEFAULTS, IZ_LFS_DUPLICATES, IZ_LFS_CHOOSE_ARCHIVE, IZ_LFS_CHOOSE_DONOR, IZ_LFS_EXTRACT, IZ_LFS_EXTRACTING,
    IZ_LFS_CONFIRM_SAVE, IZ_LFS_CONFIRM_BITS, IZ_LFS_CONFIRM_SERVICES, IZ_LFS_CONFIRM_ROUTE,
    IZ_LFS_MESSAGE, IZ_LFS_CONFIRM_IMPORT, IZ_LFS_CONFIRM_DUPLICATES, IZ_LFS_DELETE_DUPLICATES,
    IZ_LFS_CONFIRM_COPY, IZ_LFS_MODSETS, IZ_LFS_GAME_ERROR, IZ_LFS_DONOR_ERROR, IZ_LFS_RETURN_SELECT, IZ_LFS_RETURN_CONFIRM, IZ_LFS_MODFILES,
    IZ_LFS_MODPROFILES, IZ_LFS_MODPROFILE_REPLACE, IZ_LFS_MODPROFILE_DELETE, IZ_LFS_CLEAN_CONFIRM, IZ_LFS_MODZIP, IZ_LFS_MODZIP_CONFIRM, IZ_LFS_HOME_TITLES, IZ_LFS_HOME_VERSIONS, IZ_LFS_HOME_PACKS, IZ_LFS_HOME_CONFIRM, IZ_LFS_PATCHES, IZ_LFS_PATCH_DETAIL, IZ_LFS_PATCH_CONFIRM, IZ_LFS_PREPARE_IMAGE, IZ_LFS_PATCH_SOURCE, IZ_LFS_ARCHIVE_RECOVERY,
    IZ_LFS_ATMOSPHERE, IZ_LFS_MODS_MENU, IZ_LFS_MOD_UPLOAD, IZ_LFS_MOD_DELETE, IZ_LFS_SAVED_DATA, IZ_LFS_CHOOSE_DIRECT
} IzLayeredScreen;

enum { IZ_MODS_IMPORT, IZ_MODS_PROFILES, IZ_MODS_CLEAN, IZ_MODS_PATCHES,
       IZ_MODS_PREPARE, IZ_MODS_HOME, IZ_MODS_ATMOSPHERE, IZ_MODS_SETS, IZ_MODS_DELETE, IZ_MODS_MENU_COUNT };
static inline bool iz_layered_mod_screen(IzLayeredScreen screen) {
    switch (screen) {
        case IZ_LFS_MOD_UPLOAD: case IZ_LFS_MODS_MENU: case IZ_LFS_MODSETS: case IZ_LFS_ATMOSPHERE:
        case IZ_LFS_MODPROFILES: case IZ_LFS_MODPROFILE_REPLACE: case IZ_LFS_MODPROFILE_DELETE:
        case IZ_LFS_MODFILES: case IZ_LFS_MODZIP: case IZ_LFS_MODZIP_CONFIRM: case IZ_LFS_MOD_DELETE:
        case IZ_LFS_PREPARE_IMAGE: case IZ_LFS_CLEAN_CONFIRM: return true;
        default: return false;
    }
}

typedef struct {
    IzLayeredScreen screen;
    int cursor;
} IzLayeredPage;

typedef struct {
    uint64_t tick, done, total;
    double rate;
    unsigned seconds;
} IzCopyEstimate;

typedef struct {
    LfsSupport support;
    IzPathHost paths_grant;
    IzPathHost external_grant;  // Bound to this external game only.
    LfsPreview preview;
    LfsUserSelector select_user;
    IzLayeredSettings settings, defaults;
    IzLayeredEdits edits;
    IzLayeredMetadata metadata;
    IzExternalGame external;
    char external_endpoint[22];  // Empty for USB, bound during PC discovery.
    IzSwitchCopy previous_copy;
    IzLayeredProgress extraction;
    IzCopyEstimate copy_estimate;
    IzLayeredScreen screen;
    IzLayeredPage history[IZ_LAYERED_HISTORY];
    unsigned history_count;
    char path[512], keys[512], settings_root[256], folder[256], data[256], slot[256], self_slot[256], mods[256];
    char nsz_cache[512], nsz_target[256], romfs_source[544];
    char archive_unfinished[512];
    char name[128], message[640], donor_issue[300];
    uint64_t id, unpack_bytes, member, fresh_image, archive_title, import_bytes, import_exefs_bytes, copy_bytes, free_bytes, attempt;
    IzPreparationSpace space;
    IzLayeredScreen space_screen;
    bool space_checks_donor;
    uint64_t return_donor;
    char return_home[256];
    bool return_new;
    uint64_t host_candidate;  // Live Switch 1 host for this launch only.
    unsigned automatic_slot_from;
    uint64_t fallback_donor;  // cleared on leaving the launch or editing its settings
    bool free_known, keep_previous, pick_after_measure, import_estimated;
    uint64_t measure_started;
    bool separate_mods, separate_saves;
    bool archive, direct, nsz, nsz_importing, prepared_switch1, prepared_switch2, settings_only;
    bool sibling_parts;
    bool defaults_unreadable, settings_unreadable;
    bool reuse_romfs, keep_prepared, replace_previous, replace_confirmed, preview_ready, bits_ok, services_ok, cancel_unpack;
    bool save_folder_unavailable;
    bool (*dlc_progress)(void *, uint64_t, uint64_t);
    void *dlc_context;
    int cursor, donor_count, archive_count, source_record;
    int profile_slot, edit_profile_slot, mod_focus;
    bool mods_loaded;
    bool clean_once, clean_was_settings;
    IzModArchive mod_archive;
    IzModRemoval mod_removal;
    IzAtmosphereMods atmosphere;
    char mod_zip[96];
    IzHomePack home_pack;
    uint64_t home_application, home_observed;
    IzHomeRevision home_revision;
    bool home_catalog;

    bool checking_donor;
    BrDonorReading donor_readings[IZ_LAYERED_CHOICES];
    uint64_t donors[IZ_LAYERED_CHOICES];
    char donor_names[IZ_LAYERED_CHOICES][80];
    LfsStartupUser donor_users[IZ_LAYERED_CHOICES];
    IzLayeredArchiveEntry choices[IZ_LAYERED_ARCHIVE_TITLES];
} IzLayeredSession;

static inline bool iz_edit_dirty(const IzLayeredSession *l) {
    const bool defaults=l->screen==IZ_LFS_DEFAULTS;
    const IzSettingsDraft *d=defaults ? &l->edits.defaults : l->screen==IZ_LFS_SAVED_DATA ?
        &l->edits.saves : &l->edits.launch;
    return d->active && (iz_settings_differ(&d->settings,defaults ? &l->defaults : &l->settings) ||
        (!defaults && d->keep_prepared!=l->keep_prepared));
}

static inline bool iz_layered_launch_only(const IzLayeredSession *l) {
    return (l->nsz || l->prepared_switch1 || l->prepared_switch2 || l->external.title) && !l->settings_only;
}

static inline unsigned iz_layered_method(const IzLayeredSession *l) {
    return l->prepared_switch2 ? IZ_LAYERED_ENABLED : l->settings.method;
}

static inline bool iz_layered_switch1_data(const IzLayeredSession *l) {
    return l->nsz || (l->external.title && (l->metadata.kind == 1 || l->metadata.kind == 4));
}

static inline bool iz_layered_switch2_session(const IzLayeredSession *l) {
    // A Switch 1 archive can carry Edition metadata. Keep its own configuration.
    return !iz_layered_switch1_data(l) && !l->prepared_switch1 &&
           ((l->id >> 56) == 4 || l->metadata.kind == 3);
}

static inline unsigned iz_layered_effective_slot(const IzLayeredSession *l) {
    return l->profile_slot > 0 ? (unsigned)l->profile_slot : l->settings.slot;
}
static inline bool iz_layered_prefer_running(const IzLayeredSession *l) {
    if (!iz_layered_switch2_session(l) || l->external.title || (l->id >> 56) != 4) return false;
    if (l->settings.mode == IZ_DONOR_AUTO) return true;
    // Older versions remembered the last donor without an explicit pin.
    // Keep an installed copy's own save policy and all new manual choices.
    return l->settings.mode == IZ_DONOR_TITLE && !l->settings.pinned_donor &&
           (l->settings.donor >> 56) == 4 && !iz_layered_donor_is_self(l->settings.donor, l->id);
}
void iz_layered_measure_space(IzLayeredSession *l, const char *app);

static inline bool iz_layered_standin_default(const IzLayeredSession *l) {
    const int kind = l->metadata.kind;
    if (kind == 2 || kind == 3)
        return !iz_layered_switch1_data(l) && lfs_native_switch2(l->id, kind);
    return kind != 4;
}

static inline bool iz_layered_standin_on(const IzLayeredSession *l) {
    return l->metadata.kind != 4 && (l->settings.standin == IZ_STANDIN_ON ||
        (l->settings.standin == IZ_STANDIN_AUTO && iz_layered_standin_default(l)));
}

static inline bool iz_layered_card_saves(const IzLayeredSession *l) {
    return iz_layered_standin_on(l) && l->settings.sdsaves;
}

static inline bool iz_layered_row_visible(const IzLayeredSession *l, int row) {
    if (l->external.title && l->settings_only) {
        if (l->screen == IZ_LFS_SAVED_DATA)
            return row == IZ_LAYERED_SLOT_ROW || (row == IZ_LAYERED_SD_ROW && iz_layered_standin_on(l)) ||
                   (row == IZ_LAYERED_SELF_SLOT_ROW && l->settings.self);
        return row == IZ_LAYERED_DONOR_ROW || row == IZ_LAYERED_SAVED_DATA_ROW || row == IZ_LAYERED_SELF_ROW ||
               row == IZ_LAYERED_MODS_ROW || (row == IZ_LAYERED_STANDIN_ROW && l->metadata.kind != 4) ||
               (row == IZ_LAYERED_GPU_ROW && (iz_gpu_override_available(&l->support) || l->settings.gpu_mib));
    }
    if (l->screen == IZ_LFS_SAVED_DATA && l->metadata.kind == 4)
        return row == IZ_LAYERED_SLOT_ROW || (row == IZ_LAYERED_SELF_SLOT_ROW && l->settings.self);
    if (l->screen == IZ_LFS_SAVED_DATA)
        return row == IZ_LAYERED_SLOT_ROW || row == IZ_LAYERED_SD_ROW ||
            (row == IZ_LAYERED_SELF_SLOT_ROW && l->settings.self) || row == IZ_LAYERED_IMPORT_ROW;
    if (l->settings_only && ((row==IZ_LAYERED_MODS_ROW && l->separate_mods) ||
                             (row==IZ_LAYERED_SAVED_DATA_ROW && l->separate_saves))) return false;
    if (row == IZ_LAYERED_SLOT_ROW || row == IZ_LAYERED_SD_ROW ||
        row == IZ_LAYERED_SELF_SLOT_ROW || row == IZ_LAYERED_IMPORT_ROW) return false;
    if (row == IZ_LAYERED_GPU_ROW)
        return l->settings_only && l->id && iz_layered_method(l) != IZ_LAYERED_DIRECT &&
               (iz_gpu_override_available(&l->support) || l->settings.gpu_mib);
    if (!l->nsz && row == IZ_LAYERED_KEEP_ROW) return false;
    if (row == IZ_LAYERED_ASK_ROW && iz_layered_switch2_session(l) && l->direct) return false;
    if (!l->nsz && !l->prepared_switch1 && !l->prepared_switch2) return true;
    return row != IZ_LAYERED_METHOD_ROW && row != IZ_LAYERED_ASK_ROW &&
        !(row == IZ_LAYERED_START_ROW && l->settings_only);
}

static inline bool iz_layered_has_donor(const IzLayeredSession *l) {
    return l->settings.mode == IZ_DONOR_TITLE && l->settings.donor != 0;
}

// An unprepared archive may be either 32- or 64-bit. Browsing preferences
// must not inflate the selected update just to discover that distinction.
static inline bool iz_layered_donor_candidates(const IzLayeredSession *l) {
    return l->nsz && !l->nsz_cache[0] && (l->import_estimated || (l->settings_only && !l->import_bytes));
}

static inline int iz_layered_donor_modes(const IzLayeredSession *l) {
    return l->nsz ? (l->settings_only ? 1 : 0) : IZ_DONOR_TITLE;
}

static inline bool iz_layered_full_donors(const IzLayeredSession *l) {
    return !l->external.title && iz_layered_switch2_session(l) && lfs_native_switch2(l->id, l->metadata.kind);
}

static inline int iz_layered_current_row(const IzLayeredSession *l) {
    for (int i = 0; i < l->donor_count; ++i)
        if (l->donor_users[i].current) return i;
    return -1;
}

static inline int br_donor_focus(const IzLayeredSession *l) {
    const int row = l->cursor == IZ_DONOR_CURRENT ? iz_layered_current_row(l) :
        l->cursor - iz_layered_donor_modes(l);
    return row >= 0 && row < l->donor_count && !l->donor_users[row].blocked ? row : -1;
}

static inline const char *iz_layered_donor_block(const IzLayeredSession *l, int cursor) {
    if (!iz_layered_full_donors(l)) return NULL;
    const int offset = iz_layered_donor_modes(l);
    int index = cursor - offset;
    if (cursor == IZ_DONOR_CURRENT) {
        index = iz_layered_current_row(l);
        if (index < 0) return "Open BreRun from a compatible Switch 2 game.";
    } else if (index < 0) {
        bool low_edition = false;
        for (int i = 0; i < l->donor_count; ++i) {
            if (l->donor_users[i].blocked) continue;
            if (l->metadata.kind != 2 || l->donor_users[i].family != LFS_FAMILY_EDITION ||
                !l->donor_users[i].low_memory) return NULL;
            low_edition = true;
        }
        if (low_edition) return "Available Editions have low stack or reserve. Check the titles below.";
        return "No compatible donor is available. Check the titles below.";
    }
    if (index >= l->donor_count) return "Refresh the donor list.";
    const LfsStartupUser row = l->donor_users[index];
    return row.blocked ? lfs_donor_reason(row.blocked, l->metadata.kind) : NULL;
}

static inline bool iz_layered_uses_host(const IzLayeredSession *l) {
    return l->host_candidate && !l->settings_only &&
        (l->settings.mode == IZ_DONOR_AUTO || l->settings.mode == IZ_DONOR_CURRENT);
}

int iz_layered_external_options_begin(IzLayeredSession *, const char *app, const IzExternalGame *, const IzExternalOptions *);
int iz_layered_external_begin(IzLayeredSession *, const char *app, const IzExternalGame *,
                              const char *local_folder, IzExternalKind, const char *endpoint, IzPathHost grant);
void iz_layered_open_member(IzLayeredSession *, const char *app, const char *path, const char *name, uint64_t id);
void iz_layered_open(IzLayeredSession *, const char *app, const char *path, const char *name,
                     uint64_t id, bool archive, bool direct, bool nsz);
void iz_layered_preview(IzLayeredSession *);
void iz_layered_show(IzLayeredSession *, IzLayeredScreen);
bool iz_layered_back(IzLayeredSession *);
bool iz_layered_save_game_settings(IzLayeredSession *);
void iz_layered_measure_import(IzLayeredSession *, const char *app);
void iz_layered_begin_unpack(IzLayeredSession *, const char *app);
bool iz_layered_update_unpack(IzLayeredSession *, const char *app, bool cancel);
void iz_layered_stop_unpack(IzLayeredSession *);
void iz_layered_choose_archive(IzLayeredSession *, const char *app, int index);
int iz_layered_start(IzLayeredSession *, const char *app, LfsHandoffObserver handoff, void *context);
const char *iz_layered_kind(const IzLayeredSession *);
void iz_layered_log_support(const char *app, const LfsSupport *);
bool iz_layered_environment(const char *app, const LfsSupport *, uint64_t program_id);
void iz_layered_log_step(const IzLayeredSession *, const char *app, const char *step, const char *result);
bool iz_layered_game_data(const char *app, uint64_t title, bool switch1, char *out, size_t capacity);
bool iz_layered_data_candidates(const char *app, uint64_t program, bool switch1, struct IzTitleDataCandidates *out);
/* The selected Program ID locates the records. The Application ID also identifies its installed edition. */
bool iz_layered_recover_home(const char *app, uint64_t program, uint64_t application, bool switch1,
                             char *error, size_t room);
bool iz_layered_check_save_folder(IzLayeredSession *l);
bool iz_layered_duplicate(uint64_t id, const char *nup_index);
bool iz_layered_extraction_ready(uint64_t title);
bool iz_layered_switch_kit_location(const char *imported, uint64_t title, char target[256]);
bool iz_layered_switch_ready(const char *imported, uint64_t title);
void iz_layered_import(IzLayeredSession *, const char *app);

#endif
