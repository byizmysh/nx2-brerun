#include "../install_layout.h"
#include "session.h"
#include "host_donor.h"
#include "addon_catalog.h"
#include "switch_dlc.h"
#include "environment.h"
#include "save_slot.h"
#include "split_romfs.h"
#include "../boot.h"
#include "../external_cache.h"
#include "../save_backup.h"
#include "../save_history.h"
#include "../settings.h"
#include "../switch_archive.h"
#include "../storage_verify.h"
#include <switch.h>
#ifdef IZ_HAS_SWITCH1
#include "nsz_import.h"
extern void r129_iz_nsz_import(void *);
#endif

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define GAME_ROOT IZ_SHARED_DATA "/games"

#ifdef IZ_HAS_SWITCH1
static IzNszImport nsz_job;
static Thread nsz_worker;
#endif

bool iz_layered_environment(const char *app, const LfsSupport *support, uint64_t program_id) {
    char path[512];
    if (!iz_app_data_prepare(app) || !iz_app_data_path(app, IZ_LAYERED_STATUS_LOG, path, sizeof(path))) return false;
    FILE *file = fopen(path, "w");
    if (!file) return false;
    fprintf(file, "kaiHEN answered: %s\nProtocol: %d\nLayeredFS phase: %d\nLayeredFS usable: %s\n%s\n",
            support->answered ? "yes" : "no", support->protocol, support->phase,
            support->usable ? "yes" : "no", support->why);
    char root[704];
    if (iz_app_data_path(app, "", root, sizeof root)) fprintf(file, "App data directory: %s\n", root);
    fprintf(file, "Executing NRO: %s\n", app ? app : "unknown");
    fputs("Donor recovery: close the game, then reopen BreRun. This launch route provides no per-request exit event.\n", file);
    if (support->ready_host_pid)
        fprintf(file, "Active HEN process ID: %llu\n", (unsigned long long)support->ready_host_pid);
    fprintf(file, "External RomFS paths: %s\n", support->confirmed_paths ?
            "confirmed by the player for this session" : "unconfirmed; standard staging applies");
    iz_environment_config(file, "sdmc:/kaihen/config/kaihen.ini", program_id);
    const bool ok = !ferror(file) && !fflush(file);
    return fclose(file) == 0 && ok;
}

void iz_layered_log_support(const char *app, const LfsSupport *support) {
    iz_layered_environment(app, support, 0);
}

static bool ready_folder(const char *directory) {
    return iz_game_layout_prepare(directory);
}

static void log_step(const char *path, const IzLayeredSession *l, const char *step, const char *result) {
    FILE *file = fopen(path, "a");
    if (!file) return;
    fprintf(file, "%016llx | %016llx | %s | %s | %s\n", (unsigned long long)l->attempt,
            (unsigned long long)l->id, l->path, step, result && *result ? result : "No additional details");
    fclose(file);
}

void iz_layered_log_step(const IzLayeredSession *l, const char *app, const char *step, const char *result) {
    char path[512];
    if (iz_app_data_prepare(app) && iz_app_data_path(app, IZ_LAYERED_PREPARE_LOG, path, sizeof path)) log_step(path, l, step, result);
    if (l->data[0] && ready_folder(l->data)) {
        snprintf(path, sizeof path, "%s/layered-log.txt", l->data);
        log_step(path, l, step, result);
    }
}

bool iz_layered_game_data(const char *app, uint64_t title, bool switch1, char *out, size_t capacity) {
#ifdef IZ_HAS_SWITCH1
    if (switch1) {
        return iz_title_data_path(app, title, "nsz-", "-layeredfs", true, out, capacity);
    }
#else
    (void)switch1;
#endif
    return iz_game_data_path(app, title, out, capacity);
}

bool iz_layered_data_candidates(const char *app, uint64_t program, bool switch1, IzTitleDataCandidates *out) {
#ifndef IZ_HAS_SWITCH1
    switch1 = false;
#endif
    return iz_title_data_candidates(app, program, switch1 ? "nsz-" : "nup-", switch1 ? "-layeredfs" : "",
                                    switch1, out);
}

bool iz_layered_recover_home(const char *app, uint64_t program, uint64_t application, bool switch1,
                             char *error, size_t room) {
    IzTitleDataCandidates candidates;
    if (!iz_layered_data_candidates(app, program, switch1, &candidates)) {
        snprintf(error, room, "Could not open this game's data folder.");
        return false;
    }
    // The active save folder may have changed since the HOME operation began.
    for (size_t i = 0; i < candidates.count; ++i)
        if (!iz_home_recover_game(candidates.paths[i], application, error, room)) return false;
    return true;
}

static void data_path(IzLayeredSession *l, const char *app) {
    if (!iz_layered_game_data(app, l->id, iz_layered_switch1_data(l), l->data, 199)) l->data[0] = 0;
    l->profile_slot = l->data[0] ? iz_modsets_binding(l->data) : 0;
}

static void read_folder(IzLayeredSession *l, const char *app, const char *path) {
    if (!iz_layered_folder(path, &l->metadata) || !l->metadata.title) {
        if (l->nsz || l->archive || l->id >> 56 != 4 ||
            (l->direct && l->settings.method != IZ_LAYERED_ENABLED)) return;
        IzLayeredMetadata split = {.title = l->id, .kind = 2, .aspace = -1};
        if (!iz_split_probe(path, l->id, &split.bytes, &split.romfs_parts)) return;
        l->metadata = split;
        l->sibling_parts = true;
    }
    const int n = snprintf(l->folder, sizeof(l->folder), "%s", path);
    if (n < 0 || n >= (int)sizeof(l->folder) || strpbrk(l->folder, "\t\r\n")) {
        l->folder[0] = 0;
        return;
    }
    l->id = l->metadata.title;
    data_path(l, app);
}

static void extraction_path(uint64_t title, char path[256]) {
    snprintf(path, 256, GAME_ROOT "/%016llx", (unsigned long long)(title & ~UINT64_C(0xfff)));
}

bool iz_layered_extraction_ready(uint64_t title) {
    if (!title) return false;
    char path[256];
    IzLayeredMetadata metadata;
    extraction_path(title, path);
    return iz_layered_folder(path, &metadata) && metadata.title == (title & ~UINT64_C(0xfff));
}

static void read_extraction(IzLayeredSession *l, const char *app) {
    if (!l->id) return;
    char target[256];
    extraction_path(l->id, target);
    read_folder(l, app, target);
    // Older NSP/XCI extractions could label a Switch 1 program as an Edition
    // from its first opcode. The archive's 01 program identity is authoritative.
    if (l->archive && iz_layered_archive(l->path) && l->metadata.title >> 56 == 1 && l->metadata.kind != 4)
        l->metadata.kind = 1;
}

#ifdef IZ_HAS_SWITCH1
static bool nsz_identity(Sha256Context *hash, const char *root, const char *file, bool optional) {
    char path[544];
    snprintf(path, sizeof path, "%s/%s", root, file);
    FILE *in = fopen(path, "rb");
    if (!in) return optional && errno == ENOENT;
    unsigned char bytes[IZ_IMPORT_ID_SIZE + 1];
    const size_t size = fread(bytes, 1, sizeof bytes, in);
    const bool ok = size == IZ_IMPORT_ID_SIZE + !optional && fgetc(in) == EOF && !ferror(in);
    fclose(in);
    if (ok) sha256ContextUpdate(hash, bytes, IZ_IMPORT_ID_SIZE);
    return ok;
}

static bool switch_stage_identity(const char *imported, uint64_t title, char target[256]) {
    Sha256Context hash;
    unsigned char digest[SHA256_HASH_SIZE];
    sha256ContextCreate(&hash);
    if (!nsz_identity(&hash, imported, "source.id", false) ||
        !nsz_identity(&hash, imported, "update.id", true)) return false;
    sha256ContextGetHash(&hash, digest);
    snprintf(target, 256, IZ_SWITCH_STAGE_ROOT "/%016llx-%016llx",
             (unsigned long long)title, (unsigned long long)iz_le64(digest));
    return true;
}

static bool switch_import_paths(const char *imported, uint64_t title, char target[256], char image[544],
                                uint64_t *bytes) {
    const int length = snprintf(image, 544, "%s/romfs.bin", imported);
    if (length < 0 || length >= 544) return false;
    struct stat st;
    if (!lstat(image, &st) && S_ISDIR(st.st_mode)) {
        if (!iz_layered_split_image(image, bytes) || iz_probe_exefs_title(imported) != title) return false;
    } else {
        uint64_t probed;
        if (!iz_probe_loose(imported, bytes, &probed) || probed != title || !*bytes) return false;
    }
    return switch_stage_identity(imported, title, target);
}

static bool switch_copy_ready(const char *target, const char *image, uint64_t title, uint64_t bytes,
                              IzLayeredMetadata *metadata, bool *borrow) {
    *borrow = iz_layered_switch_folder(target, image, metadata);
    return (*borrow || iz_layered_folder(target, metadata)) &&
        metadata->title == title && (metadata->kind == 1 || metadata->kind == 3 || metadata->kind == 4) && metadata->bytes == bytes;
}

// Only validate a requested override. A System launch must not create a
// temporary console language change. Read the guest, never the donor.
static uint64_t guest_language(const char *folder, IzGameLanguage selected) {
    const uint64_t original = iz_game_language_code(selected);
    char path[544];
    struct stat st;
    if (!original || !folder || !*folder ||
        snprintf(path, sizeof path, "%s/control.nacp", folder) >= (int)sizeof path ||
        lstat(path, &st) || !S_ISREG(st.st_mode) || st.st_size != 0x4000) return original;
    FILE *f = fopen(path, "rb");
    if (!f) return original;
    unsigned char bytes[4];
    bool ok = !fseek(f, 0x302c, SEEK_SET) && fread(bytes, 1, sizeof bytes, f) == sizeof bytes && !ferror(f);
    if (fclose(f) || !ok) return original;
    return iz_game_language_code(iz_supported_language(selected, 0, iz_le32(bytes)));
}

static bool read_native_control(const char *folder, unsigned char control[0x4000]) {
    char path[544];
    if (snprintf(path, sizeof path, "%s/control.nacp", folder) >= (int)sizeof path) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    const bool ok = fread(control, 1, 0x4000, f) == 0x4000 && !ferror(f);
    fclose(f);
    return ok;
}

static bool cache_native_control(const char *folder, const unsigned char control[0x4000]) {
    char path[544], pending[560];
    if (snprintf(path, sizeof path, "%s/control.nacp", folder) >= (int)sizeof path ||
        snprintf(pending, sizeof pending, "%s.tmp", path) >= (int)sizeof pending) return false;
    struct stat st;
    // Do not replace existing metadata or follow a surprising destination.
    if (!lstat(path, &st)) return S_ISREG(st.st_mode) && st.st_size >= 0x4000;
    if (errno != ENOENT) return false;
    FILE *f = fopen(pending, "wb");
    if (!f) return false;
    bool ok = fwrite(control, 1, 0x4000, f) == 0x4000 && !fflush(f) && !fsync(fileno(f));
    if (fclose(f)) ok = false;
    if (ok) ok = !rename(pending, path);
    if (!ok) unlink(pending);
    return ok;
}

static void read_nsz(IzLayeredSession *l, const char *app) {
    l->nsz_cache[0] = l->nsz_target[0] = l->folder[0] = l->romfs_source[0] = 0;
    l->reuse_romfs = false;
    l->fresh_image = 0;
    l->unpack_bytes = 0;
    uint64_t title, bytes;
    unsigned char flags;
    if (!iz_switch1_import_member(l->path, l->member, l->nsz_cache, &title, &flags)) {
        l->nsz_cache[0] = 0;
        if (!l->id) {
            IzSwitchArchivePreview archive;
            if (iz_switch1_member_preview(l->path, l->keys, l->member, false, false, NULL, &archive) && archive.title >> 56 == 1) {
                l->id = archive.title;
                data_path(l, app);
            }
        }
        return;
    }
    l->id = title;
    l->keep_prepared = iz_layered_switch_pinned(title);
    // This cache belongs to the Switch 1 importer. Preserve actual AArch32,
    // but do not infer Switch 2 Edition from a program instruction.
    const int kind = (flags & 1) ? 1 : 4;
    l->metadata.aspace = (flags >> 1) & 7;
    l->metadata.kind = kind;
    data_path(l, app);
    unsigned char control[0x4000];
    bool control_known = read_native_control(l->nsz_cache, control);
    if (!control_known) {
        IzSwitchArchivePreview archive;
        if (iz_switch1_member_preview(l->path, l->keys, l->member, false, false, NULL, &archive) &&
            archive.title == title && archive.control_known) {
            memcpy(control, archive.control, sizeof control);
            control_known = cache_native_control(l->nsz_cache, control);
        }
    }
    char image[544];
    if (!switch_import_paths(l->nsz_cache, title, l->nsz_target, image, &bytes)) return;
    l->unpack_bytes = bytes;
    struct stat st;
    l->reuse_romfs = !lstat(image, &st) && (S_ISDIR(st.st_mode) || (S_ISREG(st.st_mode) && (uint64_t)st.st_size == bytes));
    IzLayeredMetadata metadata;
    bool borrow;
    if (switch_copy_ready(l->nsz_target, image, title, bytes, &metadata, &borrow)) {
        if ((metadata.kind == 4) != (kind == 4) || (kind == 4 && metadata.aspace != l->metadata.aspace)) return;
        l->metadata = metadata;
        l->metadata.kind = kind;
        if (control_known) cache_native_control(l->nsz_target, control);
        if (!metadata.save && !metadata.journal &&
            !iz_switch_save_allocation_read(l->nsz_cache, &l->metadata.save, &l->metadata.journal)) {
            IzSwitchArchivePreview archive;
            if (iz_switch1_member_preview(l->path, l->keys, l->member, false, false, NULL, &archive) && archive.title == title) {
                l->metadata.save = archive.save_size;
                l->metadata.journal = archive.save_journal;
                iz_switch_save_allocation_cache(l->nsz_cache, archive.save_size, archive.save_journal);
            }
        }
        snprintf(l->folder, sizeof l->folder, "%s", l->nsz_target);
        if (borrow) strcpy(l->romfs_source, image);
    }
}

static void run_switch_import(void *argument) {
    const IzLayeredSession *l = argument;
    if (atomic_load_explicit(&nsz_job.cancelled, memory_order_relaxed)) {
        atomic_store_explicit(&nsz_job.finished, true, memory_order_release);
        return;
    }
    uint64_t space;
    if (!nsz_job.measure) {
        if (lfs_in_place())
            snprintf(nsz_job.error, sizeof nsz_job.error, "Restore the previous game before importing.");
        else if (iz_layered_free_space(&space) && space < l->import_bytes)
            snprintf(nsz_job.error, sizeof nsz_job.error,
                     "The import needs %llu more bytes. Free space in SD card storage.",
                     (unsigned long long)(l->import_bytes - space));
        if (nsz_job.error[0]) {
            atomic_store_explicit(&nsz_job.finished, true, memory_order_release);
            return;
        }
    }
    r129_iz_nsz_import(&nsz_job);
}

static bool start_nsz_import(IzLayeredSession *l, bool measure) {
    if (!l->keys[0]) {
        snprintf(l->message, sizeof l->message, "Put a readable prod.keys beside nx2-brerun.nro or in SD:/switch/.");
        return false;
    }
    nsz_job = (IzNszImport){.member = l->member, .keys_path = l->keys, .measure = measure, .native_layered = true};
    snprintf(nsz_job.source, sizeof nsz_job.source, "%s", l->path);
    atomic_init(&nsz_job.cancelled, false);
    atomic_init(&nsz_job.finished, false);
    atomic_init(&nsz_job.progress, 0);
    Result rc = threadCreate(&nsz_worker, run_switch_import, l, NULL, 0x80000, 0x30, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&nsz_worker);
        if (R_FAILED(rc)) threadClose(&nsz_worker);
    }
    if (R_FAILED(rc)) {
        snprintf(l->message, sizeof l->message, "Could not start the Switch game import (0x%x).", rc);
        return false;
    }
    l->nsz_importing = true;
    l->extraction = (IzLayeredProgress){0};
    l->extraction.total = measure ? 0 : 100;
    snprintf(l->extraction.stage, sizeof l->extraction.stage, "%s",
             measure ? "Checking the space required for import…" : "Importing the original Switch files");
    return true;
}

static void finish_nsz_worker(IzLayeredSession *l) {
    threadWaitForExit(&nsz_worker);
    threadClose(&nsz_worker);
    l->nsz_importing = false;
}
#endif

bool iz_layered_switch_kit_location(const char *imported, uint64_t title, char target[256]) {
    target[0] = 0;
#ifdef IZ_HAS_SWITCH1
    return imported && *imported && title && switch_stage_identity(imported, title, target);
#else
    (void)imported; (void)title;
    return false;
#endif
}

bool iz_layered_switch_ready(const char *imported, uint64_t title) {
#ifdef IZ_HAS_SWITCH1
    char target[256], image[544];
    uint64_t bytes;
    IzLayeredMetadata metadata;
    bool borrow;
    return switch_import_paths(imported, title, target, image, &bytes) &&
        switch_copy_ready(target, image, title, bytes, &metadata, &borrow);
#else
    (void)imported;
    (void)title;
    return false;
#endif
}

bool iz_layered_duplicate(uint64_t id, const char *nup_index) {
    return iz_layered_nup_copy_ready(GAME_ROOT, id, nup_index);
}

static void find_launch_slots(IzLayeredSession *l) {
    if (!iz_layered_slot_path(l->data, iz_layered_effective_slot(l), l->slot, sizeof l->slot))
        l->slot[0] = 0;
    if (!iz_layered_slot_path(l->data, l->settings.self_slot, l->self_slot, sizeof l->self_slot))
        l->self_slot[0] = 0;
}

static LfsGame make_request(IzLayeredSession *l) {
    IzPathHost *grant = l->external.title ? &l->external_grant : &l->paths_grant;
    const LfsSupport live = iz_path_observe(grant);
    l->support = live;
    find_launch_slots(l);
    l->mods[0] = 0;
    return (LfsGame){.home = l->folder, .standard_whole = live.usable && live.protocol == 14,
        .content_bytes = l->metadata.bytes, .content_parts = l->metadata.romfs_parts,
        .confirmed_paths = live.confirmed_paths, .paths_grant = grant,
        .external = l->external.title ? &l->external : NULL,
        .external_endpoint = l->external_endpoint[0] ? l->external_endpoint : NULL,
        .romfs_source = l->romfs_source[0] ? l->romfs_source : NULL,
        .data = l->data, .saves = l->slot, .fallback_donor = l->fallback_donor,
        .skip_user_mods = l->clean_once,
        .mods = NULL,
        .name = l->name, .title = l->id, .attempt = l->attempt, .kind = l->metadata.kind, .aspace = l->metadata.aspace,
        .save = l->metadata.save, .journal = l->metadata.journal, .mode = (int)l->settings.mode,
        .chosen = l->settings.donor, .self = l->settings.self, .whole = l->settings.whole,
        .self_saves = l->settings.self_slot ? l->self_slot : NULL,
        .native_resources = live.usable && live.protocol == 14,
        .launch_host = iz_path_host(&live), .gpu_mib = l->settings.gpu_mib,
        .card_save = l->slot[0] ? iz_layered_slot_size(l->slot) : 0, .ngc = l->settings.ngc,
        .overlay32 = l->metadata.kind == 4 && !l->external.title && l->settings.overlay32,
        .standin = iz_layered_standin_on(l), .sdsaves = iz_layered_card_saves(l),
        .require_known_bits = l->metadata.kind == 4, .bits_ok = l->bits_ok, .svc_ok = l->services_ok};
}

static const char save_folder_error[] =
    "The selected LayeredFS save folder is unavailable. Check the slot on microSD, then try again.";

static bool launch_slot_readable(const IzLayeredSession *l) {
    const bool own_slot_ok = !l->settings.self_slot || l->self_slot[0];
    if (l->preview.donor && l->preview.self) return own_slot_ok;
    return l->slot[0] && (l->preview.donor || !l->settings.self || own_slot_ok);
}

bool iz_layered_check_save_folder(IzLayeredSession *l) {
    find_launch_slots(l);
    if (launch_slot_readable(l)) return true;
    strcpy(l->message, save_folder_error);
    return false;
}

void iz_layered_preview(IzLayeredSession *l) {
    memset(&l->preview, 0, sizeof(l->preview));
    l->preview_ready = true;
    l->save_folder_unavailable = false;
    if (!l->support.usable || !l->folder[0]) return;
    if (!l->data[0]) {
        l->save_folder_unavailable = true;
        strcpy(l->preview.why, save_folder_error);
        return;
    }
    LfsGame game = make_request(l);
    game.prefer_running = iz_layered_prefer_running(l);
    const bool try_host = iz_layered_uses_host(l);
    if (try_host) {
        game.mode = IZ_DONOR_TITLE;
        game.chosen = l->host_candidate;
    }
    lfs_preview(&game, &l->preview);
    if (try_host && !iz_host_donor_fits(l->host_candidate, game.kind, game.aspace, &l->preview)) {
        if (l->settings.mode == IZ_DONOR_AUTO) {
            game.mode = IZ_DONOR_AUTO;
            game.chosen = 0;
            lfs_preview(&game, &l->preview);
            if (l->preview.donor && l->preview.donor != l->host_candidate)
                l->host_candidate = 0;
        }
        if (l->host_candidate) {
            if (!l->preview.why[0])
                snprintf(l->preview.why, sizeof l->preview.why, "The current Switch 1 host could not be verified as compatible. Choose a donor.");
            l->preview.donor = 0;
            l->preview.choose_again = 1;
        }
    }
    l->save_folder_unavailable = !launch_slot_readable(l);
    if (l->save_folder_unavailable) strcpy(l->preview.why, save_folder_error);
}

bool iz_layered_import_stage(const char *imported, char target[256]) {
#ifdef IZ_HAS_SWITCH1
    uint64_t title = iz_probe_exefs_title(imported);
    return title && switch_stage_identity(imported, title, target);
#else
    (void)imported;
    (void)target;
    return false;
#endif
}

static void reset_layered_session(IzLayeredSession *l, uint64_t id) {
    LfsSupport support = l->support;
    if (l->external.title) support.confirmed_paths = l->paths_grant.pid != 0;
    IzPathHost grant = l->paths_grant;
    memset(l, 0, sizeof(*l));
    l->support = support;
    l->paths_grant = grant;
    l->attempt = armGetSystemTick();
    l->id = id & ~UINT64_C(0xfff);
    l->metadata.aspace = -1;
}

static void load_layered_defaults(IzLayeredSession *l, const char *app) {
    if (!iz_app_data_path(app, ".launch", l->settings_root, sizeof(l->settings_root))) l->settings_root[0] = 0;
    const IzLayeredConfigStatus status = iz_layered_settings_load(l->settings_root, &l->defaults);
    l->defaults_unreadable = !l->settings_root[0] || status == IZ_CONFIG_ERROR;
    l->defaults.gpu_mib = 0;  // Graphics overrides belong to a single game.
    const IzLibrarySettings library=iz_load_library_settings();
    l->defaults.slot=library.save_slot;
    // Inherit only on dual-mode local Switch 2 folders. A per-title
    // layered.cfg is loaded afterwards and always takes priority.
    if (l->direct && !l->archive && !l->nsz && l->path[0] &&
        (l->id>>56)==4 && l->defaults.method==IZ_LAYERED_AUTO) {
        if (library.route_error) l->defaults_unreadable=true;
        else if (library.layered2) l->defaults.method=IZ_LAYERED_ENABLED;
    }
}

static IzLayeredConfigStatus session_settings(IzLayeredSession *l, IzLayeredSettings *settings) {
    const IzLayeredConfigStatus status = l->id && !l->data[0] ? IZ_CONFIG_ERROR : iz_layered_settings_load(l->data, settings);
    l->settings_unreadable = status == IZ_CONFIG_ERROR ||
        (status == IZ_CONFIG_MISSING && l->defaults_unreadable);
    if (l->settings_unreadable) {
        snprintf(l->message, sizeof l->message,
                 "Could not read %s. Check layered.cfg on the microSD and reopen the game. No save slot was selected.",
                 status == IZ_CONFIG_ERROR ? "this game's launch settings" : "the default launch settings");
        l->history_count = 0;
        l->screen = IZ_LFS_MESSAGE;
        return IZ_CONFIG_ERROR;
    }
    if (status == IZ_CONFIG_MISSING) *settings = l->defaults;
    return status;
}

static int load_external_game_settings(IzLayeredSession *l, const char *app, const IzExternalGame *game,
                                       const IzLayeredMetadata *metadata) {
    l->external = *game;
    l->metadata = *metadata;
    l->id = metadata->title;
    const char *base = strrchr(game->folder, '/');
    const char *name = l->metadata.name[0] ? l->metadata.name : base && base[1] ? base + 1 : game->folder;
    snprintf(l->name, sizeof l->name, "%.*s", (int)sizeof l->name - 1, name);
    load_layered_defaults(l, app);
    data_path(l, app);
    if (!l->data[0] || l->profile_slot < 0) {
        reset_layered_session(l, 0);
        return EIO;
    }
    const IzLayeredConfigStatus status = session_settings(l, &l->settings);
    if (status == IZ_CONFIG_ERROR) {
        reset_layered_session(l, 0);
        return EIO;
    }
    if (status == IZ_CONFIG_MISSING && iz_layered_switch1_data(l)) {
        l->settings.self = false;
        l->settings.mode = IZ_DONOR_AUTO;
        l->settings.donor = 0;
    }
    return 0;
}

int iz_layered_external_options_begin(IzLayeredSession *l, const char *app, const IzExternalGame *game,
                                      const IzExternalOptions *options) {
    if (!l) return EINVAL;
    reset_layered_session(l, 0);
    if (!app || !game || !options || !game->title || !game->folder[0] ||
        !memchr(game->folder, 0, sizeof game->folder) || !memchr(options->name, 0, sizeof options->name) ||
        (game->kind != 1 && game->kind != 2 && game->kind != 4) ||
        (game->kind != options->kind && !(game->kind == 1 && options->kind == 3)) ||
        (options->kind == 4 && (options->aspace < 0 || options->aspace > 7))) return EINVAL;
    IzLayeredMetadata metadata = {.title=game->title, .kind=options->kind, .aspace=options->aspace,
        .bytes=game->image_bytes, .romfs_parts=game->parts};
    strcpy(metadata.name, options->name);
    l->support = iz_path_observe(&l->paths_grant);
    l->settings_only = true;
    l->cursor = IZ_LAYERED_DONOR_ROW;
    return load_external_game_settings(l, app, game, &metadata);
}

int iz_layered_external_begin(IzLayeredSession *l, const char *app, const IzExternalGame *game,
                              const char *local_folder, IzExternalKind kind, const char *endpoint, IzPathHost grant) {
    if (!l) return EINVAL;
    reset_layered_session(l, 0);
    if (!app || !game || !local_folder || !game->title || !game->folder[0] ||
        strnlen(game->folder, sizeof game->folder) == sizeof game->folder ||
        (kind != IZ_EXTERNAL_USB && kind != IZ_EXTERNAL_PC) ||
        (kind == IZ_EXTERNAL_PC && (!endpoint || !*endpoint || strnlen(endpoint, sizeof l->external_endpoint) >= sizeof l->external_endpoint)) ||
        (kind == IZ_EXTERNAL_USB && endpoint && *endpoint)) return EINVAL;
    if (strnlen(local_folder, sizeof l->folder) >= sizeof l->folder) return ENAMETOOLONG;
    if (!iz_external_cache_path(local_folder, game->title)) return EINVAL;
    l->support = iz_path_observe(&l->paths_grant);
    if (!iz_path_same_host(iz_path_host(&l->support), grant) || grant.protocol != 14) return EACCES;
    IzLayeredMetadata metadata;
    if (!iz_layered_external_folder(local_folder, game, &metadata)) return EBADMSG;
    l->external_grant = grant;
    l->support.confirmed_paths = true;
    strcpy(l->folder, local_folder);
    if (kind == IZ_EXTERNAL_PC) strcpy(l->external_endpoint, endpoint);
    return load_external_game_settings(l, app, game, &metadata);
}

static void open_session(IzLayeredSession *l, const char *app, const char *path, const char *name,
                         uint64_t id, bool archive, bool direct, bool nsz, uint64_t member) {
    reset_layered_session(l, id);
    l->member = member;
    l->archive = archive;
    l->direct = direct;
    l->nsz = nsz;
    if (nsz) l->metadata.kind = 1;
    l->cursor = nsz ? IZ_LAYERED_DONOR_ROW : IZ_LAYERED_START_ROW;
    snprintf(l->path, sizeof(l->path), "%s", path);
    snprintf(l->name, sizeof(l->name), "%s", name);
    if (archive || nsz) iz_find_import_keys(app, l->keys, sizeof(l->keys));
    data_path(l, app);
    load_layered_defaults(l, app);
    if (l->support.usable) {
#ifdef IZ_HAS_SWITCH1
        if (nsz) read_nsz(l, app);
        else
#endif
        if (archive) read_extraction(l, app);
        else if (path[0]) read_folder(l, app, path);
    }
    const IzLayeredConfigStatus status = session_settings(l, &l->settings);
    if (status == IZ_CONFIG_ERROR) return;
    if (!nsz && !archive && (!direct || l->settings.method == IZ_LAYERED_ENABLED) &&
        (l->id >> 56) == 4 && !l->profile_slot && !l->settings.slot_selected) {
        const unsigned previous = l->settings.slot;
        l->settings.slot = iz_layered_initial_slot(app, l->id, l->data, previous, l->settings.self_slot);
        if (previous != l->settings.slot) l->automatic_slot_from = previous;
    }
    if (direct && !archive && !nsz && path[0] && l->support.usable && !l->folder[0] &&
        l->id >> 56 == 4 && l->settings.method == IZ_LAYERED_ENABLED) read_folder(l, app, path);
    if (nsz) {
        l->settings.method = IZ_LAYERED_ENABLED;
        if (status == IZ_CONFIG_MISSING) {
            l->settings.self = false;
            l->settings.mode = IZ_DONOR_AUTO;
            l->settings.donor = 0;
        }
        l->keep_prepared = iz_layered_switch_pinned(l->id);
    }
}

void iz_layered_open(IzLayeredSession *l, const char *app, const char *path, const char *name,
                     uint64_t id, bool archive, bool direct, bool nsz) {
    open_session(l, app, path, name, id, archive, direct, nsz, 0);
}

void iz_layered_open_member(IzLayeredSession *l, const char *app, const char *path, const char *name, uint64_t id) {
    open_session(l, app, path, name, id, false, false, true, id);
}

bool iz_layered_save_game_settings(IzLayeredSession *l) {
    return !l->settings_unreadable && l->data[0] && iz_layered_settings_write(l->data, &l->settings) &&
        (!l->nsz || iz_layered_set_switch_pinned(l->id, l->keep_prepared));
}

void iz_layered_show(IzLayeredSession *l, IzLayeredScreen screen) {
    if (l->screen == screen) return;
    if (l->history_count < sizeof l->history / sizeof *l->history)
        l->history[l->history_count++] = (IzLayeredPage){l->screen, l->cursor};
    l->screen = screen;
}

bool iz_layered_back(IzLayeredSession *l) {
    if (!l->history_count) return false;
    const IzLayeredPage page = l->history[--l->history_count];
    l->screen = page.screen;
    l->cursor = page.cursor;
    return true;
}

void iz_layered_choose_archive(IzLayeredSession *l, const char *app, int index) {
    l->folder[0] = 0;
    l->metadata = (IzLayeredMetadata){.aspace = -1};
    l->bits_ok = l->services_ok = false;
    l->fallback_donor = 0;
    l->id = l->archive_title = l->choices[index].title;
    l->unpack_bytes = l->copy_bytes = l->choices[index].bytes;
    l->free_known = iz_layered_free_space(&l->free_bytes);
    if (l->choices[index].name[0])
        snprintf(l->name, sizeof(l->name), "%s", l->choices[index].name);
    data_path(l, app);
    read_extraction(l, app);
    if (session_settings(l, &l->settings) == IZ_CONFIG_ERROR) return;
    iz_layered_preview(l);
}

void iz_layered_measure_import(IzLayeredSession *l, const char *app) {
    l->cancel_unpack = false;
#ifdef IZ_HAS_SWITCH1
    l->measure_started = armGetSystemTick();
    l->copy_estimate = (IzCopyEstimate){0};
    const bool started = start_nsz_import(l, true);
    iz_layered_log_step(l, app, "Measure import", started ? "Started" : l->message);
    iz_layered_show(l, started ? IZ_LFS_EXTRACTING : IZ_LFS_MESSAGE);
#else
    (void)app;
    iz_layered_show(l, IZ_LFS_MESSAGE);
#endif
}

void iz_layered_begin_unpack(IzLayeredSession *l, const char *app) {
    l->cancel_unpack = false;
    l->copy_estimate = (IzCopyEstimate){0};
    l->extraction = (IzLayeredProgress){0};
#ifdef IZ_HAS_SWITCH1
    if (l->nsz) {
        bool started = false;
        if (!l->nsz_cache[0]) {
            started = start_nsz_import(l, false);
        } else if (!l->nsz_target[0]) {
            snprintf(l->message, sizeof l->message, "The matching Switch import has incomplete ExeFS or RomFS files.");
        } else if (!ready_folder(IZ_SHARED_DATA) || !ready_folder(IZ_SWITCH_STAGE_ROOT)) {
            snprintf(l->message, sizeof l->message, "Could not create the LayeredFS copy directory.");
        } else {
            if (l->screen == IZ_LFS_ARCHIVE_RECOVERY)
                started = iz_layered_recover_switch(l->nsz_cache, l->nsz_target, l->id, l->unpack_bytes,
                                                   l->name, l->replace_previous ? l->previous_copy.folder : "",
                                                   l->previous_copy.bytes, l->archive_unfinished,
                                                   l->message, sizeof l->message);
            else started = iz_layered_stage_switch(l->nsz_cache, l->nsz_target, l->id, l->unpack_bytes,
                                                  l->name, l->replace_previous ? l->previous_copy.folder : "",
                                                  l->previous_copy.bytes, l->fresh_image,
                                                  l->message, sizeof l->message);
            l->fresh_image = 0;
        }
        if (started && !l->nsz_importing) l->extraction = (IzLayeredProgress){.stage = "Preparing the LayeredFS copy"};
        iz_layered_log_step(l, app, l->nsz_importing ? "Import Switch archive" : "Prepare LayeredFS copy",
                            started ? "Started" : l->message);
        iz_layered_show(l, started ? IZ_LFS_EXTRACTING : IZ_LFS_MESSAGE);
        return;
    }
#endif
    if (!l->id || !l->data[0] || !ready_folder(IZ_SHARED_DATA) || !ready_folder(GAME_ROOT)) {
        snprintf(l->message, sizeof(l->message), "Could not create the extraction folder on the SD card.");
    } else {
        char destination[256];
        snprintf(destination, sizeof(destination), GAME_ROOT "/%016llx", (unsigned long long)l->id);
        const bool started = l->screen == IZ_LFS_ARCHIVE_RECOVERY ?
            iz_layered_recover_archive(l->path, destination, l->keys, l->archive_title,
                                       l->archive_unfinished, l->message, sizeof(l->message)) :
            iz_layered_unpack(l->path, destination, l->keys, l->archive_title, l->message, sizeof(l->message));
        if (started) {
            iz_layered_log_step(l, app, "Unpack archive", "Started");
            iz_layered_show(l, IZ_LFS_EXTRACTING);
            return;
        }
    }
    iz_layered_log_step(l, app, "Unpack archive", l->message);
    iz_layered_show(l, IZ_LFS_MESSAGE);
}

static void finish_unpack(IzLayeredSession *l, const char *app) {
    const char *step = l->nsz ? "Prepare LayeredFS copy" : "Unpack archive";
    if (l->extraction.recovery[0]) {
        snprintf(l->archive_unfinished, sizeof l->archive_unfinished, "%s", l->extraction.recovery);
        iz_layered_log_step(l, app, step, l->extraction.error);
        l->screen = IZ_LFS_ARCHIVE_RECOVERY;
        return;
    }
    if (l->extraction.error[0]) {
        snprintf(l->message, sizeof(l->message), "%s", l->extraction.error);
    } else {
#ifdef IZ_HAS_SWITCH1
        if (l->nsz) read_nsz(l, app);
        else
#endif
        read_extraction(l, app);
        if (l->folder[0]) {
            iz_layered_log_step(l, app, step, l->extraction.stage);
            l->replace_confirmed = l->replace_previous = false;
            if (!l->nsz) iz_layered_preview(l);
            l->screen = IZ_LFS_SETTINGS;
            return;
        }
        snprintf(l->message, sizeof(l->message), "The extracted folder has no readable game metadata.");
    }
    iz_layered_log_step(l, app, step, l->message);
    l->screen = IZ_LFS_MESSAGE;
}

static bool update_copy_estimate(IzLayeredSession *l) {
    const uint64_t done = l->extraction.done, total = l->extraction.total;
    const uint64_t now = armGetSystemTick();
    IzCopyEstimate *sample = &l->copy_estimate;
    const unsigned previous = sample->seconds;
    if (!total || done >= total || (l->nsz_importing && done <= 5) ||
        !sample->tick || sample->total != total || done < sample->done) {
        *sample = (IzCopyEstimate){.tick = now, .done = done, .total = total};
        return previous != 0;
    }
    const uint64_t elapsed = armTicksToNs(now - sample->tick);
    if (done > sample->done && elapsed >= UINT64_C(1000000000)) {
        const double rate = (done - sample->done) * 1e9 / elapsed;
        sample->rate = sample->rate > 0 ? sample->rate * 0.75 + rate * 0.25 : rate;
        sample->tick = now;
        sample->done = done;
    } else if (elapsed >= UINT64_C(10000000000)) {
        sample->rate = 0;
        sample->tick = now;
        sample->done = done;
    }
    const double seconds = sample->rate > 0 ? ceil((total - done) / sample->rate) : 0;
    sample->seconds = seconds < UINT32_MAX ? (unsigned)seconds : UINT32_MAX;
    return previous != sample->seconds;
}

bool iz_layered_update_unpack(IzLayeredSession *l, const char *app, bool cancel) {
#ifdef IZ_HAS_SWITCH1
    if (l->nsz_importing) {
        if (cancel) atomic_store_explicit(&nsz_job.cancelled, true, memory_order_relaxed);
        if (!atomic_load_explicit(&nsz_job.finished, memory_order_acquire)) {
            const unsigned percent = atomic_load_explicit(&nsz_job.progress, memory_order_relaxed);
            const bool changed = percent != l->extraction.done;
            l->extraction.done = percent;
            return update_copy_estimate(l) || changed;
        }
        finish_nsz_worker(l);
        const char *step = nsz_job.measure ? "Measure import" : "Import Switch archive";
        if (nsz_job.succeeded) {
            if (nsz_job.measure) {
                l->import_bytes = nsz_job.required_bytes;
                l->import_exefs_bytes = nsz_job.exefs_bytes;
                l->import_estimated = nsz_job.program_flags == 0xff;
                if (!l->import_estimated) {
                    l->metadata.kind = (nsz_job.program_flags & 1) ? 1 : 4;
                    l->metadata.aspace = (nsz_job.program_flags >> 1) & 7;
                }
                char result[96];
                snprintf(result, sizeof result, "%s %llu bytes in %llu ms",
                         l->import_estimated ? "Header estimate" : "Measured", (unsigned long long)l->import_bytes,
                         (unsigned long long)(armTicksToNs(armGetSystemTick()-l->measure_started)/1000000));
                iz_layered_log_step(l, app, step, result);
                l->screen = IZ_LFS_SETTINGS;
                return true;
            }
            const uint64_t prior_id = l->id;
            read_nsz(l, app);
            IzLayeredSettings saved;
            const IzLayeredConfigStatus config = prior_id == l->id ? IZ_CONFIG_MISSING : session_settings(l, &saved);
            if (config == IZ_CONFIG_ERROR) return true;
            if (config == IZ_CONFIG_READY) {
                if (!l->settings_only && l->settings.mode == IZ_DONOR_TITLE && l->settings.donor) {
                    saved.mode = l->settings.mode;
                    saved.donor = l->settings.donor;
                }
                l->settings = saved;
                l->settings.method = IZ_LAYERED_ENABLED;
            }
            if (l->nsz_target[0]) {
                if (l->reuse_romfs)
                    l->fresh_image = iz_storage_fresh_image(l->nsz_cache, l->id, l->unpack_bytes);
                iz_layered_log_step(l, app, step, l->fresh_image ? "Import verified. Reusing the checked RomFS." : "Import verified");
                l->screen = IZ_LFS_SETTINGS;
                return true;
            }
            snprintf(l->message, sizeof l->message, "The verified Switch import could not be opened.");
        } else {
            l->extraction.cancelled = !nsz_job.error[0] && atomic_load_explicit(&nsz_job.cancelled, memory_order_relaxed);
            snprintf(l->message, sizeof l->message, "%s",
                     l->extraction.cancelled ? "Import cancelled." :
                     nsz_job.error[0] ? nsz_job.error : "The Switch game import did not complete.");
        }
        iz_layered_log_step(l, app, step, l->message);
        l->screen = IZ_LFS_MESSAGE;
        return true;
    }
#endif
    if (cancel) iz_layered_cancel();
    const IzLayeredProgress before = l->extraction;
    iz_layered_poll(&l->extraction);
    if (!l->extraction.finished)
        return update_copy_estimate(l) || before.done != l->extraction.done ||
            before.total != l->extraction.total || strcmp(before.stage, l->extraction.stage);
    iz_layered_clear();
    finish_unpack(l, app);
    return true;
}

void iz_layered_stop_unpack(IzLayeredSession *l) {
#ifdef IZ_HAS_SWITCH1
    if (l->nsz_importing) {
        atomic_store_explicit(&nsz_job.cancelled, true, memory_order_relaxed);
        finish_nsz_worker(l);
        return;
    }
#else
    (void)l;
#endif
    iz_layered_stop();
}

int iz_layered_start(IzLayeredSession *l, const char *app, LfsHandoffObserver handoff, void *context) {
    if (l->settings_unreadable) return -1;
    l->preview.pinned_launch_nonce = 0;
    l->preview.content_changed = 0;
    l->preview.donor_memory_error = 0;
    IzPathHost *grant = l->external.title ? &l->external_grant : &l->paths_grant;
    const bool requested_paths = l->external.title || grant->pid != 0;
    if (requested_paths && !iz_path_observe(grant).confirmed_paths) {
        l->support.confirmed_paths = false;
        snprintf(l->message, sizeof l->message, IZ_PATH_CONFIRMATION_LOST);
        return -1;
    }
    if (l->profile_slot < 0) {
        snprintf(l->message, sizeof l->message, "Could not read the mod selection and its save slot.");
        return -1;
    }
    if (!l->data[0] || !l->folder[0]) {
        snprintf(l->message, sizeof(l->message), "Could not open the game's data or content folder.");
        return -1;
    }
    if ((l->nsz || l->external.title) && lfs_put_back(l->message, sizeof l->message) < 0) return -1;
    l->message[0] = 0;
    if (!iz_layered_recover_home(app, l->id, l->id, iz_layered_switch1_data(l), l->message, sizeof l->message)) return -1;
    if (!ready_folder(l->data)) {
        snprintf(l->message, sizeof(l->message), "Could not open the game's data or content folder.");
        return -1;
    }
    if (l->nsz && !l->settings_only && !iz_layered_uses_host(l) && !iz_layered_settings_write(l->data, &l->settings)) {
        snprintf(l->message, sizeof l->message, "Could not save the selected donor.");
        return -1;
    }
    LfsGame game = make_request(l);
    IzAddonCatalog addons;
#ifdef IZ_HAS_SWITCH1
    if (l->nsz && game.kind == 1 && game.standin && !game.external && !l->preview.self) {
        IzDlcRequest request = {.member=l->member, .reader_path=l->keys, .progress=l->dlc_progress, .context=l->dlc_context};
        if (!iz_dlc_for_launch(l->path,l->data,game.title,&request,&addons,l->message,sizeof l->message)) return -1;
        if (addons.count) game.addons = &addons;
    }
#endif
    if (game.kind == 2 && game.standin && !game.external && l->metadata.nup_index[0]) {
        bool enabled;
        if (!iz_read_game_dlc(app, game.title, &enabled)) {
            snprintf(l->message, sizeof l->message, "Could not read the DLC setting. Check the SD card.");
            return -1;
        }
        if (enabled) {
            if (!iz_addon_catalog(game.home, game.title, &addons)) {
                snprintf(l->message, sizeof l->message, "Could not read prepared DLC. Check the NUP or turn off bundled DLC.");
                return -1;
            }
            if (addons.count) game.addons = &addons;
        }
    }
    if (requested_paths && !game.confirmed_paths) {
        snprintf(l->message, sizeof l->message, IZ_PATH_CONFIRMATION_LOST);
        return -1;
    }
    if (!launch_slot_readable(l)) {
        strcpy(l->message, save_folder_error);
        return -1;
    }
    if (l->automatic_slot_from && !l->profile_slot && !l->settings.slot_selected && !l->preview.self) {
        if (iz_layered_initial_slot(app, l->id, l->data, l->automatic_slot_from, l->settings.self_slot) != l->settings.slot) {
            snprintf(l->message, sizeof l->message, "Save slots changed. Reopen Saved data and check the LayeredFS slot.");
            return -1;
        }
        IzLayeredSettings chosen = l->settings;
        chosen.slot_selected = true;
        if (!iz_layered_settings_write(l->data, &chosen)) {
            snprintf(l->message, sizeof l->message, "Could not save the selected LayeredFS slot. Check the microSD card.");
            return -1;
        }
        l->settings = chosen;
        l->automatic_slot_from = 0;
    }
    // A retry can reuse the open menu session, but needs its own immutable save audit.
    const uint64_t now = armGetSystemTick();
    l->attempt = now > l->attempt ? now : l->attempt + 1;
    game.attempt = l->attempt;
    game.handoff = handoff;
    game.handoff_context = context;
    game.recovery_nonce = randomGet64();
    if (iz_layered_switch1_data(l))
        game.language = guest_language(game.home, iz_switch1_game_language(app, l->id));
    else if (iz_layered_switch2_session(l)) {
        game.require_user = true;
        game.select_user = l->select_user;
        // Read the guest's preference at launch, including a one-time LayeredFS
        // request from a Direct card. The donor has its own independent settings.
        game.language = guest_language(game.home, iz_game_language(app, l->id));
        game.require_language = game.language != 0;
    }
    if (l->preview.donor) {
        game.mode = IZ_DONOR_TITLE;
        game.chosen = l->preview.donor;
    }
    int result = lfs_launch(&game, &l->preview, l->message, sizeof(l->message));
    l->support.confirmed_paths = grant->pid != 0;
    return result;
}

const char *iz_layered_kind(const IzLayeredSession *l) {
    switch (l->metadata.kind) {
        case 1: return "Switch game (64-bit)";
        case 2: return "Switch 2 game";
        case 3: return "Switch 2 Edition";
        case 4: return "Switch game (32-bit)";
        default: return "Type is checked after unpacking";
    }
}

void iz_layered_import(IzLayeredSession *l, const char *app) {
    char source[512], target[256];
    const bool found =
#ifdef IZ_HAS_SWITCH1
        iz_layered_switch1_data(l) ? iz_switch1_save_source(app, l->id, source, sizeof source) :
#endif
        iz_game_save_path(app, l->id, source, sizeof source);
    if (!l->data[0] || !found) {
        snprintf(l->message, sizeof(l->message), "The game must have a known title ID to copy its save.");
        return;
    }
    const unsigned slot = !l->preview.sdsaves && l->preview.self && l->settings.self_slot ?
        l->settings.self_slot : iz_layered_effective_slot(l);
    const IzLayeredSlotPath resolved = iz_layered_slot_path(l->data, slot, target, sizeof target);
    if (resolved == IZ_SLOT_UNAVAILABLE) {
        strcpy(l->message, save_folder_error);
        return;
    }
    const bool pending = resolved == IZ_SLOT_PRESENT && iz_import_save_pending(source, target);
    if (resolved == IZ_SLOT_PRESENT && !pending) {
        snprintf(l->message, sizeof(l->message), "Choose an unused slot. Slot %u already exists.", slot);
        return;
    }
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
    size_t root_count = 0;
    unsigned free_slots = 0;
    // The pending slot itself is occupied. Check earlier folders for the
    // same logical slot before confirming the copy in the current folder.
    const size_t first_root = pending ? 1 : 0;
    if (!iz_save_history_roots(app, l->id, iz_layered_switch1_data(l), roots, &root_count) ||
        !root_count || strcmp(roots[0], l->data) ||
        (root_count > first_root && !iz_save_free_slots(roots + first_root, root_count - first_root, &free_slots))) {
        snprintf(l->message, sizeof(l->message), "Could not check the save slot across both installations.");
        return;
    }
    if (root_count > first_root && !(free_slots & (1u << slot))) {
        snprintf(l->message, sizeof(l->message), "Choose an unused slot. Slot %u already exists.", slot);
        return;
    }
    AccountUid users[8];
    s32 count = 0;
    Result rc = accountInitialize(AccountServiceType_Application);
    if (R_SUCCEEDED(rc)) {
        rc = accountListAllUsers(users, 8, &count);
        accountExit();
    }
    if (R_FAILED(rc) || count < 1 || count > 8) {
        snprintf(l->message, sizeof(l->message), "Could not read the console's users (0x%x).", rc);
        return;
    }
    char names[8][33];
    for (s32 i = 0; i < count; ++i)
        snprintf(names[i], sizeof(names[i]), "%016llx%016llx",
                 (unsigned long long)users[i].uid[1], (unsigned long long)users[i].uid[0]);
    const IzSaveBackupResult copied = pending ? iz_confirm_import_save(source, target, names, count) :
                                                iz_import_save_slot(source, target, names, count);
    const char *message = copied == IZ_SAVE_BACKUP_DONE ?
        (pending ? "Card write confirmed for the imported save." : "Direct-loader save copied to the selected LayeredFS slot.") :
        copied == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED ?
        "The save slot was published, but the SD card could not confirm its final write. Check the slot before use." :
        pending ? "Could not verify the imported save in this slot." :
        copied == IZ_SAVE_BACKUP_EMPTY ? "There is no direct-loader save to copy." :
        "The save could not be copied. Check that the card is writable and the slot is unused.";
    snprintf(l->message, sizeof(l->message), "%s", message);
    if (copied == IZ_SAVE_BACKUP_DONE || copied == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED) iz_layered_preview(l);
}
