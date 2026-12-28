// SPDX-License-Identifier: GPL-2.0-or-later

#include "../../embedded_assets.h"
#include "../addon_catalog.h"

// A game started in place of a title installed on the console, through kaiHEN's LayeredFS (lfs_run.h). The steps and their
// care are nx2-layered's (its layered/launcher.c, MIT), with the game's folders given when it starts:
//   1. what an earlier start moved is put back using BreRun's shared recovery record;
//   2. the title to run in place of, the "donor", is picked as the game's settings say;
//   3. the game's code and files, and its mods, are moved into sdmc:/kaihen/contents/<donor's folder>/ (renamed on the card,
//      nothing copied), setting aside a folder of mods the donor had there;
//   4. Optional upstream stand-in/SD configuration is staged; otherwise the existing donor save swap is used;
//      legacy routes still copy the donor's saves aside and put the game's saves in their place;
//   5. the system is asked to start the donor: kaiHEN serves the game's code and files in its place.
// The game report is layered-log.txt. The shared recovery report is IZ_LFS_RESTORE_LOG.
#include "lfs_run.h"
#include "../../save_backup.h"
#include "../../sd_entry_count.h"
#include "lfs_core.h"
#include "../../display_text.h"
#include "lfs_donor.h"
#include "../donor_fit.h"
#include "../file_return.h"
#include "../native_resources.h"
#include "../language.h"
#include "../direct_metadata.h"
#include "../modsets.h"
#include "../save_slot.h"
#include "../split_romfs.h"
#include "../loose_exefs.h"
#include "../romfs_paths.h"
#include "../external_image.h"
#include "../../external_cache.h"
#include "../prepared_romfs.h"
#include "../save_audit.h"
#include "../../library_cache.h"
#include "../patch_catalog.h"
#include "../../settings.h"
#include "../launch_observation.h"
#include "../launch_recovery.h"
#include "../return_snapshot.h"
#include "../bridge.h"

#include <fcntl.h>
#include <strings.h>
#include <time.h>

#define SAVES_ROOT ROOT                                    // (.donor-saves/: nx2-layered's, so a donor's are copied once for both)
#define PATCHES IZ_LFS_PATCH_ROOT

// ---------------------------------------------------------------- what kaiHEN says of its LayeredFS
// (kaiHEN's libkaihen/include/kaihen.h: the homebrew loader passes RO's session; RO gives a session of HEN's)
enum { RO_GET_HOMEBREW_SESSION = 65004, HEN_GET_STATUS = 0, HEN_GET_LAYEREDFS_STATUS = 24, PROTOCOL_LAYEREDFS = 13 };
enum { PHASE_READY = 10, PHASE_FAILED = 11, PHASE_UNSAFE = 12, PHASE_DISABLED = 13 };

void lfs_support(LfsSupport *o) {
    memset(o, 0, sizeof *o);
    o->phase = -1;
    const Handle ro_handle = smGetServiceOverride(smEncodeName("ldr:ro"));
    if (ro_handle == INVALID_HANDLE) {
        snprintf(o->why, sizeof o->why, "This wasn't started by kaiHEN's homebrew loader, so kaiHEN can't be asked of LayeredFS.");
        return;
    }
    Service ro;
    serviceCreate(&ro, ro_handle);
    ro.own_handle = 0;  // (the loader's: not closed here)
    Handle hen_handle = INVALID_HANDLE;
    const u64 pid = 0;
    Result rc = serviceDispatchIn(&ro, RO_GET_HOMEBREW_SESSION, pid, .in_send_pid = true,
                                  .out_handle_attrs = {SfOutHandleAttr_HipcCopy}, .out_handles = &hen_handle);
    if (R_FAILED(rc)) {
        snprintf(o->why, sizeof o->why, "kaiHEN did not respond to the LayeredFS check (%x).", rc);
        return;
    }
    Service hen;
    serviceCreate(&hen, hen_handle);
    struct {
        u64 process_id;
        u32 protocol_version;
        Result initialization_result;
    } status = {0};
    rc = serviceDispatchOut(&hen, HEN_GET_STATUS, status);
    if (R_FAILED(rc)) {
        snprintf(o->why, sizeof o->why, "Could not read the active kaiHEN protocol (%x).", rc);
        serviceClose(&hen);
        return;
    }
    o->answered = 1;
    o->protocol = (int)status.protocol_version;
    if (o->protocol < PROTOCOL_LAYEREDFS) {
        snprintf(o->why, sizeof o->why, "This kaiHEN uses protocol %d. Update kaiHEN to 20261128.1 or later for LayeredFS.", o->protocol);
        serviceClose(&hen);
        return;
    }
    struct {
        u32 phase;
        Result result;
        u64 detail;
    } lfs = {0};
    rc = serviceDispatchOut(&hen, HEN_GET_LAYEREDFS_STATUS, lfs);
    serviceClose(&hen);
    if (R_FAILED(rc)) {
        snprintf(o->why, sizeof o->why, "Could not read the LayeredFS status from kaiHEN (%x).", rc);
        return;
    }
    o->phase = (int)lfs.phase;
    if (o->phase == PHASE_READY) {
        o->usable = 1;
        if (R_SUCCEEDED(status.initialization_result) && R_SUCCEEDED(lfs.result))
            o->ready_host_pid = status.process_id;
    } else if (o->phase == PHASE_DISABLED) {
        if (lfs.detail == 1 && o->protocol >= 14)
            snprintf(o->why, sizeof o->why, "LayeredFS is disabled in this session. Check [layeredfs] enabled in kaihen/config/kaihen.ini. Changes apply when HEN next starts.");
        else if (lfs.detail == 1)
            snprintf(o->why, sizeof o->why, "LayeredFS is disabled in this session. Check the older host's kaihen/layeredfs/disabled marker.");
        else
            snprintf(o->why, sizeof o->why, "The active host disabled LayeredFS (reason %llu). See kaihen/layeredfs/status.txt.", (unsigned long long)lfs.detail);
    } else if (o->phase == PHASE_FAILED || o->phase == PHASE_UNSAFE) {
        snprintf(o->why, sizeof o->why, "kaiHEN could not set up LayeredFS (%s, %x). "
                 "sdmc:/kaihen/layeredfs/status.txt says more.", o->phase == PHASE_UNSAFE ? "unsafe" : "failed", lfs.result);
    } else {
        snprintf(o->why, sizeof o->why, "kaiHEN is still setting up its LayeredFS (step %d). Open the menu again in a moment.", o->phase);
    }
}

// ---------------------------------------------------------------- BreRun launch journal
// Lines of key<tab>value: the game's folder, the donor's folder in kaiHEN's, whether the donor's own mods were set aside, the
// donor, whether saves were swapped, the saves' folder, the mods' set copied in as romfs/ (empty: none), the patches' folder copied
// in (empty: none), and whether the game's own files were a romfs/ folder.
enum { BR_LFS_ROMFS_SOURCE_CAPACITY = 544, BR_LFS_SAVE_EXPORTS_READY = 3 };
typedef struct {
    char home[256], slot[256], mods[256], patches[256];
    char romfs_source[BR_LFS_ROMFS_SOURCE_CAPACITY], prepared_sha[65];
    bool prepared_previous;
    u64 external_title; // Recovery validates this cache generation entirely on the SD card.
    u64 folder, donor, ini_fingerprint, save_audit_attempt;
    u64 report_game, report_attempt, report_nonce, report_donor, report_program;
    int kept, saves, sdsaves, stock_standin, romfs_dir, locale_sdk, content_restored, save_roster, romfs_replace;
    unsigned save_started;
    IzNativeResourceEdit native_edit;
    // Read-only identity of the journal selected for this recovery.
    unsigned long journal_crc;
    int journal_source;
} BrLaunchState;

#include "layered/launch_record.h"
#define BR_LFS_STATE_PREVIOUS BR_LFS_STATE ".previous"

static bool switch_romfs_source(const char *path) {
    if (strncmp(path, "sdmc:/", 6) || strlen(path) >= BR_LFS_ROMFS_SOURCE_CAPACITY ||
        strpbrk(path + 6, "\\:\t\r\n"))
        return false;
    char relative[BR_LFS_ROMFS_SOURCE_CAPACITY];
    snprintf(relative, sizeof relative, "%s", path + 6);
    char *image = strrchr(relative, '/');
    if (!image || strcmp(image, "/romfs.bin")) return false;
    *image = 0;
    char *import = strrchr(relative, '/');
    if (!import || !iz_library_switch1_import_dir(import + 1)) return false;
    *import = 0;
    return iz_library_game_path(relative);
}

static int state_write(const BrLaunchState *s) {
    if (!is_dir("sdmc:/switch") && mkdir("sdmc:/switch", 0777)) return -1;
    if (!is_dir(KAIHEN_APP_ROOT) && mkdir(KAIHEN_APP_ROOT, 0777)) return -1;
    if (!br_journal_field(s->home, sizeof s->home) || !br_journal_field(s->slot, sizeof s->slot) ||
        !br_journal_field(s->mods, sizeof s->mods) || !br_journal_field(s->patches, sizeof s->patches) ||
        !br_journal_field(s->romfs_source, sizeof s->romfs_source) ||
        !br_journal_field(s->prepared_sha, sizeof s->prepared_sha)) return -1;
    BrJournalText record = {0};
    br_journal_add(&record, IZ_LFS_HEADER "\nrecord_format\t2\nhome\t%s\nfolder\t%016llx\nkept\t%d\ndonor\t%016llx\nslot\t%s\nmods\t%s\npatches\t%s\nromfs_dir\t%d\n",
            s->home, (unsigned long long)s->folder, s->kept, (unsigned long long)s->donor, s->slot, s->mods, s->patches,
            s->romfs_dir);
    if (s->locale_sdk) br_journal_add(&record, "locale_sdk\t1\n");
    if (s->external_title) {
        // Old readers reject this loan source before moving any files.
        br_journal_add(&record, "romfs_source\texternal-image-v1\nexternal_title\t%016llx\n",
                (unsigned long long)s->external_title);
    } else if (s->prepared_sha[0]) {
        // Older versions reject the special source and leave this journal untouched.
        br_journal_add(&record,"romfs_source\tprepared-image-v1\nromfs_loan\t%u %s\n",(unsigned)s->prepared_previous,s->prepared_sha);
        if (s->romfs_source[0]) br_journal_add(&record,"loan_origin\t%s\n",s->romfs_source);
    } else if (s->romfs_source[0]) br_journal_add(&record, "romfs_source\t%s\n", s->romfs_source);
    if (s->content_restored) br_journal_add(&record, "content_restored\t1\n");
    if (s->save_roster) br_journal_add(&record, "save_roster\t%d\n", s->save_roster);
    if (s->save_roster >= SAVE_ROSTER_VERIFIED_PREPARATION)
        br_journal_add(&record, "save_started\t%u %u\n", s->save_started, SAVE_PROFILE_LIMIT - s->save_started);
    if (s->sdsaves) br_journal_add(&record, "sdsaves\t1\n");
    if (s->stock_standin) br_journal_add(&record, "stock_standin\t1\n");
    const size_t report_at = record.size;
    if (s->report_nonce) br_journal_add(&record, "report_v1\t%016llx %016llx %016llx %016llx %016llx\n",
        (unsigned long long)s->report_game, (unsigned long long)s->report_attempt, (unsigned long long)s->report_nonce,
        (unsigned long long)s->report_donor, (unsigned long long)s->report_program);
    const size_t report_end = record.size;
    if (s->save_audit_attempt) br_journal_add(&record, "save_audit\t%016llx\n", (unsigned long long)s->save_audit_attempt);
    if (s->ini_fingerprint) br_journal_add(&record, "romfs_ini\t%016llx\n", (unsigned long long)s->ini_fingerprint);
    if (s->native_edit.mode) br_journal_add(&record, "native_memory2\t%u %08x %08x\n", s->native_edit.mode,
        (unsigned)s->native_edit.previous, (unsigned)s->native_edit.replacement);
    if (s->romfs_replace) br_journal_add(&record, "romfs_replace\t1\n");
    // All supported readers require this field. Writing it last keeps an
    // interrupted prefix from being mistaken for a complete recovery record.
    br_journal_seal(&record, report_at, report_end, s->saves);
    if (!br_journal_stage(BR_LFS_STATE ".tmp", &record)) return -1;
    struct stat status;
    const bool active = !lstat(BR_LFS_STATE, &status);
    if ((!active && errno != ENOENT) || (active && !S_ISREG(status.st_mode))) return -1;
    const bool previous = !lstat(BR_LFS_STATE_PREVIOUS, &status);
    if ((!previous && errno != ENOENT) || (previous && !S_ISREG(status.st_mode))) return -1;
    if (active) {
        if (previous && remove(BR_LFS_STATE_PREVIOUS)) return -1;
        if (rename(BR_LFS_STATE, BR_LFS_STATE_PREVIOUS)) return -1;
    }
    if (rename(BR_LFS_STATE ".tmp", BR_LFS_STATE)) {
        if (active && lstat(BR_LFS_STATE, &status) && errno == ENOENT) rename(BR_LFS_STATE_PREVIOUS, BR_LFS_STATE);
        return -1;
    }
    if (active || previous) remove(BR_LFS_STATE_PREVIOUS);
    return 0;
}
static int state_read(BrLaunchState *s) {
    memset(s, 0, sizeof *s);
    const char *path = BR_LFS_STATE;
    int source = BR_RECORD_ACTIVE;
    struct stat status;
    if (lstat(path, &status)) {
        if (errno != ENOENT) return -1;
        path = BR_LFS_STATE_PREVIOUS;
        source = BR_RECORD_PREVIOUS;
        if (lstat(path, &status)) return errno == ENOENT ? 0 : -1;
    }
    if (!S_ISREG(status.st_mode) || status.st_size <= 0 ||
        status.st_size >= (off_t)sizeof ((BrJournalText *)0)->text) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t bytes = 0;
    bool versioned = false, sealed = false;
    uLong full = 0, files = 0, expected = 0;
    char line[600];
    // Require every field regardless of its position in the record.
    // Never recover with a truncated path or a guessed flag from a torn record.
    enum { HOME_FIELD=1, FOLDER_FIELD=2, KEPT_FIELD=4, SAVES_FIELD=8, DONOR_FIELD=16,
           SLOT_FIELD=32, MODS_FIELD=64, PATCHES_FIELD=128, ROMFS_FIELD=256 };
    const unsigned required = HOME_FIELD | FOLDER_FIELD | KEPT_FIELD | SAVES_FIELD | DONOR_FIELD |
                              SLOT_FIELD | MODS_FIELD | PATCHES_FIELD | ROMFS_FIELD;
    const struct { const char *name; char *path; size_t room; unsigned field; } paths[] = {
        {"home", s->home, sizeof s->home, HOME_FIELD}, {"slot", s->slot, sizeof s->slot, SLOT_FIELD},
        {"mods", s->mods, sizeof s->mods, MODS_FIELD}, {"patches", s->patches, sizeof s->patches, PATCHES_FIELD},
    };
    unsigned got = 0;
    bool header = false;
    bool report_seen = false, started_seen = false;
    bool valid = true, loan_guard = false, loan_origin = false, external_guard = false;
    while (fgets(line, sizeof line, f)) {
        size_t length = strlen(line);
        bytes += length;
        if (bytes > (size_t)status.st_size ||
            (sealed && ((got & SAVES_FIELD) || strncmp(line, "saves\t", 6)))) {
            valid = false;
            break;
        }
        if (strncmp(line, "record_crc32\t", 13)) {
            full = crc32(full, (const Bytef *)line, (uInt)length);
            if (strncmp(line, "report_v1\t", 10)) files = crc32(files, (const Bytef *)line, (uInt)length);
        }
        if (!length || line[--length] != '\n') { valid = false; break; }
        if (length && line[length-1] == '\r') --length;
        line[length] = 0;
        if (strchr(line, '\r')) { valid = false; break; }
        if (!header) {
            if (strcmp(line, IZ_LFS_HEADER)) { valid = false; break; }
            header = true;
            continue;
        }
        char *v = strchr(line, '\t');
        if (!v) { valid = false; break; }
        *v++ = 0;
        if (!strcmp(line, "record_format")) {
            if (versioned || got || strcmp(v, "2")) { valid = false; break; }
            versioned = true;
            continue;
        }
        if (!strcmp(line, "record_crc32")) {
            if (!versioned || sealed || (got & SAVES_FIELD) || strlen(v) != 8 ||
                strspn(v, "0123456789abcdef") != 8) { valid = false; break; }
            expected = strtoul(v, NULL, 16);
            sealed = true;
            continue;
        }
        size_t i = 0;
        while (i < sizeof paths / sizeof *paths && strcmp(line, paths[i].name)) ++i;
        if (i < sizeof paths / sizeof *paths) {
            valid = valid && !(got & paths[i].field) && strlen(v) < paths[i].room && !strchr(v, '\t');
            if (valid) strcpy(paths[i].path, v);
            got |= paths[i].field;
        } else if (!strcmp(line, "folder") || !strcmp(line, "donor")) {
            const unsigned field = !strcmp(line, "folder") ? FOLDER_FIELD : DONOR_FIELD;
            valid = valid && !(got & field) && strlen(v) == 16 && strspn(v, "0123456789abcdefABCDEF") == 16;
            if (valid) {
                if (field == FOLDER_FIELD) s->folder = strtoull(v, NULL, 16);
                else s->donor = strtoull(v, NULL, 16);
            }
            got |= field;
        } else if (!strcmp(line, "kept") || !strcmp(line, "romfs_dir")) {
            const unsigned field = !strcmp(line, "kept") ? KEPT_FIELD : ROMFS_FIELD;
            valid = valid && !(got & field) && (!strcmp(v, "0") || !strcmp(v, "1"));
            if (field == KEPT_FIELD) s->kept = *v == '1';
            else s->romfs_dir = *v == '1';
            got |= field;
        } else if (!strcmp(line, "saves")) {
            valid = valid && !(got & SAVES_FIELD) && v[0] >= '0' && v[0] <= '0' + BR_LFS_SAVE_EXPORTS_READY && !v[1];
            if (valid) s->saves = v[0] - '0';
            got |= SAVES_FIELD;
        } else if (!strcmp(line, "romfs_ini")) {
            valid = valid && !s->ini_fingerprint && strlen(v) == 16 && strspn(v, "0123456789abcdef") == 16;
            s->ini_fingerprint = strtoull(v, NULL, 16);
            valid = valid && s->ini_fingerprint != 0;
        }
        else if (!strcmp(line, "native_memory2")) {
            unsigned prev, next, mode;
            char tail;
            if (s->native_edit.mode || strlen(v) != 19 || v[1] != ' ' || v[10] != ' ' ||
                strspn(v + 2, "0123456789abcdef") != 8 || strspn(v + 11, "0123456789abcdef") != 8 ||
                sscanf(v, "%u %x %x%c", &mode, &prev, &next, &tail) != 3 ||
                (mode != 1 && mode != 2 && !(mode == IZ_NATIVE_DONOR_DEFAULTS && !next))) valid = false;
            else s->native_edit = (IzNativeResourceEdit){mode, prev, next};
        }
        else if (!strcmp(line, "romfs_replace")) {
            valid = valid && !s->romfs_replace && !strcmp(v, "1");
            s->romfs_replace = 1;
        }
        else if (!strcmp(line, "save_roster")) {
            valid = valid && !s->save_roster && v[0] >= '1' && v[0] <= '0' + SAVE_ROSTER_VERIFIED_PREPARATION && !v[1];
            if (valid) s->save_roster = v[0] - '0';
        }
        else if (!strcmp(line, "save_started")) {
            unsigned check;
            char tail;
            valid = valid && !started_seen && strlen(v) <= 5 && sscanf(v, "%u %u%c", &s->save_started, &check, &tail) == 2 &&
                    s->save_started <= SAVE_PROFILE_LIMIT && check == SAVE_PROFILE_LIMIT - s->save_started;
            started_seen = true;
        }
        else if (!strcmp(line, "sdsaves")) {
            valid = valid && !s->sdsaves && !strcmp(v, "1");
            s->sdsaves = 1;
        }
        else if (!strcmp(line, "stock_standin")) {
            valid = valid && !s->stock_standin && !strcmp(v, "1");
            s->stock_standin = 1;
        }
        else if (!strcmp(line, "report_v1")) {
            // Attribution is optional. A legacy, duplicate or malformed binding must
            // never identify an attempt or block recovery of the original files.
            bool ok = !report_seen && strlen(v) == 84;
            report_seen = true;
            u64 fields[5] = {0};
            for (unsigned i = 0; ok && i < 5; ++i) {
                const char *word = v + 17 * i;
                ok = strspn(word, "0123456789abcdef") == 16 && word[16] == (i == 4 ? 0 : ' ');
                if (ok) {
                    fields[i] = strtoull(word, NULL, 16);
                    ok = fields[i] != 0;
                }
            }
            s->report_nonce = ok ? fields[2] : 0;
            s->report_game = fields[0];
            s->report_attempt = fields[1];
            s->report_donor = fields[3];
            s->report_program = fields[4];
        }
        else if (!strcmp(line, "save_audit")) {
            valid = valid && !s->save_audit_attempt && strlen(v) == 16 && strspn(v, "0123456789abcdef") == 16;
            s->save_audit_attempt = strtoull(v, NULL, 16);
            valid = valid && s->save_audit_attempt != 0;
        }
        else if (!strcmp(line, "content_restored")) {
            valid = valid && !s->content_restored && !strcmp(v, "1");
            s->content_restored = 1;
        }
        else if (!strcmp(line, "locale_sdk")) {
            valid = valid && !s->locale_sdk && !strcmp(v, "1");
            s->locale_sdk = 1;
        } else if (!strcmp(line,"romfs_loan")) {
            valid = valid && !s->prepared_sha[0] && strlen(v)==66 && (v[0]=='0' || v[0]=='1') &&
                v[1]==' ' && strspn(v+2,"0123456789abcdef")==64;
            if (valid) { s->prepared_previous = v[0]=='1'; memcpy(s->prepared_sha,v+2,65); }
        } else if (!strcmp(line, "romfs_source") && !strcmp(v, "external-image-v1")) {
            valid = valid && !external_guard;
            external_guard = true;
        } else if (!strcmp(line, "external_title")) {
            valid = valid && !s->external_title && strlen(v) == 16 && strspn(v, "0123456789abcdef") == 16;
            if (valid) s->external_title = strtoull(v, NULL, 16);
            valid = valid && s->external_title;
        } else if (!strcmp(line,"romfs_source") && !strcmp(v,"prepared-image-v1")) {
            valid = valid && !loan_guard;
            loan_guard = true;
        } else if (!strcmp(line,"romfs_source") || !strcmp(line,"loan_origin")) {
            const size_t len = strlen(v);
            valid = valid && !s->romfs_source[0] && switch_romfs_source(v);
            if (valid) memcpy(s->romfs_source, v, len + 1);
            loan_origin = !strcmp(line,"loan_origin");
        }
    }
    if (s->folder != folder_of(s->report_program) || (s->donor && folder_of(s->donor) != folder_of(s->report_donor)))
        s->report_nonce = 0;
    const bool read_failed = ferror(f) || !feof(f) || bytes != (size_t)status.st_size ||
        versioned != sealed || (sealed && expected != (s->saves ? full : files));
    const bool complete = fclose(f) == 0 && !read_failed;
    s->journal_crc = full;
    s->journal_source = source;
    return header && got == required && s->home[0] && s->folder && s->folder == folder_of(s->folder) &&
        (loan_guard == (s->prepared_sha[0] != 0)) &&
        (!loan_guard || (s->romfs_replace && !s->ini_fingerprint && (!s->romfs_source[0] || loan_origin))) &&
        (!loan_origin || loan_guard) &&
        (external_guard == (s->external_title != 0)) &&
        (external_guard ? (!loan_guard && !s->romfs_source[0] && !s->romfs_replace && !s->romfs_dir &&
            s->ini_fingerprint && iz_external_cache_path(s->home, s->external_title)) :
            !iz_external_cache_contains(s->home)) &&
        !(s->native_edit.mode && s->content_restored) && !(s->sdsaves && s->saves) &&
        (!s->stock_standin || s->sdsaves) &&
        (!s->save_audit_attempt || (s->sdsaves && s->donor && s->slot[0])) &&
        (started_seen == (s->save_roster >= SAVE_ROSTER_VERIFIED_PREPARATION)) &&
        (s->saves != BR_LFS_SAVE_EXPORTS_READY || (s->save_roster >= SAVE_ROSTER_VERIFIED_EXPORTS && s->content_restored)) &&
        (!s->saves || (s->donor && s->slot[0])) && valid && complete ? 1 : -1;
}

static bool record_swap_phase(const BrLaunchState *s) {
    BrLaunchState recorded;
    return !state_write(s) && state_read(&recorded) == 1 && recorded.saves == s->saves &&
        recorded.save_roster == s->save_roster && recorded.save_started == s->save_started &&
        recorded.folder == s->folder && recorded.donor == s->donor && !strcmp(recorded.slot, s->slot);
}

static bool commit_swap_phase(const BrLaunchState *s) {
    // A previous record must never roll back the count once a native write can begin.
    return record_swap_phase(s) && listed_path(BR_LFS_STATE_PREVIOUS) == 0 && R_SUCCEEDED(fsdevCommitDevice("sdmc"));
}

// Copy only RomFS data from flat sets. Atmosphere-style sets supply their romfs/ root.
static int mods_errors, mods_files;
static void copy_tree(const char *from, const char *to, bool flat_mods, int depth, bool skip_held_patches) {
    if (depth > 24) { mods_errors++; return; }
    uint64_t left = 0;
    if (!br_sd_entry_count(from, &left)) { mods_errors++; return; }
    DIR *d = opendir(from);
    if (!d) { mods_errors++; return; }
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) { if (errno || left) mods_errors++; break; }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!left) { mods_errors++; break; }
        --left;  // Count every entry, including intentionally skipped metadata.
        if ((flat_mods && iz_modset_flat_metadata(e->d_name)) || (skip_held_patches && iz_patch_file_held(e->d_name))) continue;
        char src[FS_MAX_PATH], dst[FS_MAX_PATH];
        if (snprintf(src, sizeof src, "%s/%s", from, e->d_name) >= (int)sizeof src ||
            snprintf(dst, sizeof dst, "%s/%s", to, e->d_name) >= (int)sizeof dst) { mods_errors++; break; }
        struct stat st;
        if (lstat(src, &st)) { mods_errors++; break; }
        if (S_ISDIR(st.st_mode)) {
            if (mkdir(dst, 0777) && (errno != EEXIST || !is_dir(dst))) { mods_errors++; break; }
            copy_tree(src, dst, false, depth + 1, false);
            if (mods_errors) break;
            continue;
        }
        if (!S_ISREG(st.st_mode)) { mods_errors++; break; }
        const bool selected = skip_held_patches && iz_patch_file_selected(e->d_name);
        char part[FS_MAX_PATH];
        if (selected && snprintf(part,sizeof part,"%s.brerun-part",dst) >= (int)sizeof part) { mods_errors++; break; }
        FILE *in = fopen(src, "rb"), *out = in ? fopen(selected ? part : dst, selected ? "wbx" : "wb") : NULL;
        const bool owns_part = selected && out;
        size_t n = 0;
        int ok = in && out && st.st_size >= 0;
        uint64_t remaining = ok ? (uint64_t)st.st_size : 0;
        while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0) {
            if (n > remaining || fwrite(buf, 1, n, out) != n) ok = 0;
            else remaining -= n;
        }
        if (remaining || (in && ferror(in))) ok = 0;
        if (out && fclose(out)) ok = 0;
        if (in && fclose(in)) ok = 0;
        if (owns_part && (!ok || !iz_patch_publish_selected(e->d_name,part,dst))) {
            unlink(part);  // An incomplete temporary never has a host-recognized patch filename.
            if (ok) { say("Skipped a game-local patch whose contents or destination changed.\n"); continue; }
        }
        if (ok) {
            mods_files++;
            if (lfs_copied) lfs_copied(lfs_progress_context, src);
        } else {
            say("Could not finish copying %s to %s.\n", src, dst);
            mods_errors++;
            break;
        }
    }
    if (closedir(d)) mods_errors++;
}

static int move_back(const char *from, const char *to, int *bad) {
    if (!to[0]) return 0;
    const int present = listed_path(from);
    if (!present) return 0;
    if (present < 0 || listed_path(to) != 0 || rename(from, to)) {
        say("  %s not moved back to %s\n", from, to);
        *bad = 1;
        return -1;
    }
    if (lfs_copied) lfs_copied(lfs_progress_context, from);
    return 0;
}

static int br_lfs_clear_state(void) {
    return clear_state(BR_LFS_STATE_PREVIOUS) && clear_state(BR_LFS_STATE) ? 0 : -1;
}

static char recovery_save_warning[300];

static bool runtime_status_value(const char *record, const char *key, char *out, size_t capacity) {
    out[0] = 0;
    const size_t key_size = strlen(key);
    bool found = false;
    for (const char *line = record; *line;) {
        const char *end = strchr(line, '\n');
        if (!end) break;
        const size_t size = (size_t)(end - line);
        if (size > key_size && !memcmp(line, key, key_size) && line[key_size] == '=') {
            const char *value = line + key_size + 1;
            const size_t length = (size_t)(end - value);
            if (found || !length || length >= capacity) { out[0] = 0; return false; }
            for (size_t i = 0; i < length; ++i)
                if ((unsigned char)value[i] < 32 || (unsigned char)value[i] > 126) { out[0] = 0; return false; }
            memcpy(out, value, length);
            out[length] = 0;
            found = true;
        }
        line = end + 1;
    }
    return found;
}

static void br_lfs_check_direct_saves(const BrLaunchState *s) {
    if (!s->sdsaves) return;
    // Older BreRun modules emitted this report. The unchanged upstream module does not.
    if (!s->stock_standin) {
        char path[350], runtime[257] = {0};
        snprintf(path, sizeof path, "%s/.brerun-runtime.txt", s->slot);
        FILE *f = fopen(path, "rb");
        if (f) {
            const size_t n = fread(runtime, 1, 256, f);
            bool ok = n == 256 && !ferror(f) && fgetc(f) == EOF;
            if (fclose(f)) ok = false;
            if (ok && !strncmp(runtime, "NXBR-SD1\n", 9)) {
                say("direct-save runtime status for attempt %016llx, slot %s:\n",
                    (unsigned long long)s->save_audit_attempt, s->slot);
                say("%s\n", runtime);
                char state[40];
                const bool known_state = runtime_status_value(runtime, "state", state, sizeof state);
                if (known_state && !strcmp(state, "hook-install-failed")) {
                    char stage[33], detail[65], result[9], result_text[32] = {0};
                    const bool has_stage = runtime_status_value(runtime, "stage", stage, sizeof stage);
                    const bool has_detail = runtime_status_value(runtime, "detail", detail, sizeof detail);
                    if (runtime_status_value(runtime, "result", result, sizeof result) &&
                        strlen(result) == 8 && strspn(result, "0123456789abcdefABCDEF") == 8)
                        snprintf(result_text, sizeof result_text, " (result 0x%s)", result);
                    if (has_stage)
                        snprintf(recovery_save_warning, sizeof recovery_save_warning,
                            "Direct-save hooks failed at %s%s: %s. Files restored; keep the runtime report and save backup.",
                            stage, result_text, has_detail ? detail : "initialization stopped");
                    else
                        snprintf(recovery_save_warning, sizeof recovery_save_warning,
                            "Game files restored, but direct-save hook setup failed. The report has no failure stage; keep the runtime report and save backup.");
                } else if (known_state && !strcmp(state, "io-error"))
                    snprintf(recovery_save_warning, sizeof recovery_save_warning,
                        "Game files restored, but the direct-save runtime reported an error. Read the slot's .brerun-runtime.txt and keep its save backup.");
                else if (known_state && (!strcmp(state, "launcher-awaiting-module") || !strcmp(state, "initializing")))
                    snprintf(recovery_save_warning, sizeof recovery_save_warning,
                        "Game files restored, but the direct-save module did not confirm startup. Read the slot's .brerun-runtime.txt before retrying.");
                else if (!known_state || (strcmp(state, "ready") && strcmp(state, "account-open") && strcmp(state, "commit-ok")))
                    snprintf(recovery_save_warning, sizeof recovery_save_warning,
                        "Game files restored, but the direct-save runtime state is unrecognized. Module startup could not be confirmed; keep the runtime report and save backup.");
            } else {
                say("direct-save runtime status could not be verified at %s\n", path);
                snprintf(recovery_save_warning, sizeof recovery_save_warning,
                    "Game files restored, but the direct-save runtime report is invalid. Module startup could not be confirmed; keep the save backup and logs before retrying.");
            }
        } else {
            say("direct-save runtime status is absent or unreadable at %s; game startup is not confirmed\n", path);
            snprintf(recovery_save_warning, sizeof recovery_save_warning,
                "Game files restored, but the direct-save runtime report is missing or unreadable. Module startup could not be confirmed; keep the save backup and logs before retrying.");
        }
    }
    if (!s->save_audit_attempt) return;
    char detail[300];
    const IzDonorAuditResult audit = iz_donor_save_audit_after(s->slot, s->donor, s->save_audit_attempt, detail, sizeof detail);
    say("donor save audit %016llx: %s\n", (unsigned long long)s->save_audit_attempt, detail);
    if (audit != IZ_DONOR_AUDIT_SAME) {
        if (recovery_save_warning[0]) {
            const size_t used = strlen(recovery_save_warning);
            snprintf(recovery_save_warning + used, sizeof recovery_save_warning - used,
                audit == IZ_DONOR_AUDIT_EMPTY_ACCOUNT ? " New empty account save. Prior files match. Keep audit files." :
                audit == IZ_DONOR_AUDIT_CHANGED
                    ? " Donor saves changed; keep audit files."
                    : " Donor save comparison failed; keep audit files.");
        } else
            snprintf(recovery_save_warning, sizeof recovery_save_warning,
                audit == IZ_DONOR_AUDIT_EMPTY_ACCOUNT ?
                    "Game files restored. One new empty account save appeared for the donor. Previous saves match. Keep the .brerun-donor audit files and check user selection before retrying." :
                audit == IZ_DONOR_AUDIT_CHANGED
                    ? "Game files restored. The donor's save list or files changed. Keep the .brerun-donor audit files and investigate before another test."
                    : "Game files restored, but the donor save comparison could not be completed. Keep the .brerun-donor audit files; layered-restore.txt explains the error.");
    }
}

static bool br_lfs_home_ready(const BrLaunchState *s) {
    if (s->external_title) return iz_external_cache_verify(s->home, s->external_title) == 0;
    char code[300], package[300], image[300];
    snprintf(code, sizeof code, "%s/exefs/main", s->home);
    snprintf(package, sizeof package, "%s/exefs.nsp", s->home);
    snprintf(image, sizeof image, "%s/%s", s->home, s->romfs_dir ? "romfs" : "romfs.bin");
    return (exists(code) || exists(package)) && exists(s->romfs_source[0] ? s->romfs_source : image);
}

static void br_stage(const char *name) {
    if (!lfs_said) return;
    char stage[96];
    snprintf(stage,sizeof stage,"@stage %s",name);
    lfs_said(lfs_progress_context,stage);
}

static int br_lfs_restore_files(BrLaunchState *s, const char **step) {
    char at[256], backup[300];
    snprintf(at, sizeof at, CONTENTS "/%016llx", (unsigned long long)s->folder);
    snprintf(backup, sizeof backup, "%s.kept", at);
    const int staged = listed_path(at), kept = listed_path(backup);
    if (staged < 0 || kept < 0 || (!s->kept && kept) || (s->kept && !staged && !kept)) {
        say("could not verify the donor's original content; leaving files and saves in place\n");
        return -1;
    }
    if (!s->content_restored && s->kept && !kept) {
        // The journal precedes the first rename. Never move an original donor folder as guest data.
        if (s->saves || s->native_edit.mode || s->patches[0] || !br_lfs_home_ready(s)) {
            say("could not verify the donor backup or pending save work; retaining the recovery journal\n");
            return -1;
        }
        say("the donor folder is still in place and the game's files are home\n");
        br_lfs_check_direct_saves(s);
        return 0;
    }
    if ((!staged || s->content_restored) && (s->native_edit.mode || !br_lfs_home_ready(s))) {
        say("could not verify the game's files at home; recovery remains pending\n");
        return -1;
    }
    br_stage("Returning game files");
    *step = "Returning the game files and removing temporary resources.";
    if (s->patches[0] && !remove_generated_dir(PATCHES)) {
        say("could not remove the generated directory " PATCHES "; recovery remains pending\n");
        return -1;
    }
    if (!s->content_restored) {
        int bad = 0;
        char from[300], to[300];
        say("Restoring game executables (ExeFS)\n");
        snprintf(from, sizeof from, "%s/exefs", at);
        if (s->locale_sdk && staged && listed_in(at, "exefs") != 0 && !iz_layered_restore_game_sdk(from)) {
            say("  the original game language modules could not be restored in %s\n", from);
            return -1;
        }
        if (s->native_edit.mode) {
            // The edit is completed and journaled before moving the guest files home.
            if (!iz_native_resource_restore(at, &s->native_edit)) {
                say("could not restore the game's original resource file; retaining the recovery journal\n");
                return -1;
            }
            s->native_edit.mode = 0;
            if (state_write(s)) return -1;
        }
        if (!stand_in_out(from, s->home)) {
            say("could not restore the original files in %s; retaining the recovery journal\n", from);
            return -1;
        }
        snprintf(to, sizeof to, "%s/exefs", s->home), move_back(from, to, &bad);
        snprintf(from, sizeof from, "%s/exefs.nsp", at), snprintf(to, sizeof to, "%s/exefs.nsp", s->home), move_back(from, to, &bad);
        if (s->ini_fingerprint) {
            if (!iz_paths_cleanup(at, s->ini_fingerprint)) {
                say("  the generated nx2.ini could not be verified and removed; recovery remains pending\n");
                return -1;
            }
        } else {
            if (s->prepared_sha[0]) {
                if (!iz_prepared_stock_move(s->slot,s->prepared_previous,s->prepared_sha,at,true)) {
                    say("The staged resource image or its cache destination changed; recovery remains pending.\n");
                    return -1;
                }
            } else {
                say("Returning game data (RomFS)\n");
                snprintf(from, sizeof from, "%s/romfs.bin", at);
                snprintf(to, sizeof to, "%s/romfs.bin", s->home);
                const char *image_home = s->romfs_source[0] ? s->romfs_source : to;
                if (s->romfs_source[0] && exists(from) == exists(image_home)) {
                    say("  expected exactly one copy of the shared RomFS at %s or %s\n", from, image_home);
                    bad = 1;
                } else move_back(from, image_home, &bad);
                snprintf(from, sizeof from, "%s/romfs.whole", at), snprintf(to, sizeof to, "%s/romfs.whole", s->home);
                if (exists(from) && exists(to) && remove(from)) bad = 1;
                move_back(from, to, &bad);
            }
            if (s->romfs_replace) {
                snprintf(from, sizeof from, "%s/romfs.replace", at);
                struct stat marker;
                const int result = lstat(from, &marker);
                if (result ? errno != ENOENT : (!S_ISREG(marker.st_mode) || marker.st_size != 0 || unlink(from))) {
                    say("  could not remove the expected empty marker at %s\n", from);
                    bad = 1;
                }
            }
            if (!s->prepared_sha[0]) {
                snprintf(from, sizeof from, "%s/romfs.layer.bin", at), snprintf(to, sizeof to, "%s/romfs.layer.bin", s->home), move_back(from, to, &bad);
                snprintf(from, sizeof from, "%s/romfs", at);
                if (s->romfs_dir) snprintf(to, sizeof to, "%s/romfs", s->home), move_back(from, to, &bad);
                else if (s->mods[0] && !remove_generated_dir(from)) bad = 1;
            }
        }
        if (bad || (staged && listed_in(at, NULL) != 0) || !br_lfs_home_ready(s)) {
            say("the donor folder is still in use or the game's files could not be verified; saves were left in place\n");
            return -1;
        }
        s->content_restored = 1;
        if (state_write(s)) return -1;
    }
    br_stage("Verifying and restoring saves");
    *step = "Returning the donor saves.";
    if (s->saves) {
        if (s->kept && !kept) {
            say("the donor's saved content folder is missing; saves were left in place\n");
            return -1;
        }
        if (staged && listed_in(at, NULL) != 0) {
            say("the donor folder is no longer clear; saves were left in place\n");
            return -1;
        }
        say("Exporting game saves and restoring the donor's saves\n");
        if (s->saves == 1 && s->save_roster >= SAVE_ROSTER_VERIFIED_EXPORTS) {
            if (swap_out_dir_mode(s->donor, s->slot, SAVES_ROOT, SAVE_PREPARE_EXPORTS, s->save_roster, s->save_started) < 0)
                return -1;
            s->saves = BR_LFS_SAVE_EXPORTS_READY;
            if (!record_swap_phase(s)) {
                say("saves: could not record the published game saves; system saves were left in place\n");
                return -1;
            }
        }
        const SaveRecoveryMode mode = s->saves == BR_LFS_SAVE_EXPORTS_READY ? SAVE_RESTORE_AFTER_EXPORTS :
                                      s->saves == 1 ? SAVE_LEGACY_EXPORT : SAVE_RESTORE_DONOR;
        const int restored = swap_out_dir_mode(s->donor, s->slot, SAVES_ROOT, mode, s->save_roster, s->save_started);
        if (restored == SAVE_RESTORE_CHANGED)
            *step = mode == SAVE_RESTORE_DONOR ? "A system save changed during preparation. Its progress and the SD copy were kept." :
                                               "A system save changed after export. Its progress and the SD copy were kept.";
        if (restored < 0) return -1;
        s->saves = 0;
        if (state_write(s)) return -1;
    }
    br_stage("Restoring the original donor folder");
    *step = "Returning the original donor folder.";
    if (!s->kept || kept) {
        if (rmdir(at) && errno != ENOENT) return -1;
        if (kept) {
            say("Restoring the donor's original mods\n");
            if (rename(backup, at)) return -1;
        }
    }
    say("%s: files and saves restored\n", s->home);
    br_lfs_check_direct_saves(s);
    return 0;
}

static void br_lfs_record_recovery(const BrLaunchState *s, IzRecoveryPhase phase, const char *detail) {
    iz_record_recovery(s->slot, s->report_game, s->report_attempt, s->report_nonce,
                       s->report_donor, s->report_program, s->sdsaves != 0, phase, detail);
}

static int br_lfs_recover(bool rollback, IzReturnSnapshot *offer, BrRecoverySelection *approved) {
    BrLaunchState s;
    const int got = state_read(&s);
    if (approved) approved->failed_step = "Checking the recovery record on microSD.";
    if (approved && got >= 0) {
        const int expected = (approved->records & BR_RECORD_ACTIVE) ? BR_RECORD_ACTIVE :
                             (approved->records & BR_RECORD_PREVIOUS);
        if (s.journal_source != expected || (got && s.journal_crc != approved->checksum)) {
            say("The selected recovery journal changed after the donor check. Retry with the donor closed.\n");
            return -1;
        }
    }
    if (got == 0) return 0;
    if (got < 0) {
        say("The recovery journal could not be read. All files were left in place.\n");
        return -1;
    }
    const char *step = "Checking the original donor folder and the staged game files.";
    recovery_save_warning[0] = 0;
    rollback = rollback || s.saves == 2;
    if (!rollback && s.saves == 1) {
        // The per-game receipt can survive a cut before saves=2 made it to the global journal.
        rollback = iz_launch_rollback_recorded(s.slot, s.report_game, s.report_attempt, s.report_nonce,
                                               s.report_donor, s.report_program);
    }
    br_lfs_record_recovery(&s, rollback ? IZ_RECOVERY_ROLLING_BACK : IZ_RECOVERY_RESTORING, NULL);
    if (rollback && s.saves == 1) {
        // No game was launched. Persist donor-only rollback before touching saves
        // so a later recovery cannot export a partially restored donor profile.
        s.saves = 2;
        if (!record_swap_phase(&s)) {
            say("Could not record donor-only rollback; files and saves were left in place.\n");
            br_lfs_record_recovery(&s, IZ_RECOVERY_ROLLBACK_INCOMPLETE, "Recording donor-only rollback before restoring saves.");
            return -1;
        }
    }
    const int result = br_lfs_restore_files(&s, &step);
    IzRecoveryPhase phase;
    if (result < 0) phase = rollback ? IZ_RECOVERY_ROLLBACK_INCOMPLETE : IZ_RECOVERY_INCOMPLETE;
    else if (recovery_save_warning[0]) phase = rollback ? IZ_RECOVERY_ROLLBACK_WARNING : IZ_RECOVERY_WARNING;
    else phase = rollback ? IZ_RECOVERY_ROLLED_BACK : IZ_RECOVERY_RESTORED;
    br_lfs_record_recovery(&s, phase, result < 0 ? step : recovery_save_warning);
    if (result < 0) {
        if (approved) approved->failed_step = step;
        return result;
    }
    // Flush the completed return before clearing the journal that can replay it.
    if (R_FAILED(fsdevCommitDevice("sdmc"))) {
        if (approved) approved->failed_step = "Could not flush the completed return to microSD.";
        say("could not flush the completed donor recovery to microSD; retaining the recovery journal\n");
        return -1;
    }
    if (br_lfs_clear_state()) {
        if (approved) approved->failed_step = "Could not clear the recovery journal.";
        say("could not clear the recovery journal after restoring the donor\n");
        return -1;
    }
    // Diagnostics are optional and run only after the donor is safely back.
    if (!rollback && (s.report_game >> 56) == 4 && (s.report_program >> 56) == 4) {
        char note[256];
        if (iz_native_startup_note(s.slot, s.report_game, s.report_attempt, s.report_nonce, s.report_donor,
                                   s.report_program, time(NULL), iz_read_startup_fault, note, sizeof note))
            say("Switch 2 launch %016llx via %016llx. %s\n", (unsigned long long)s.report_attempt,
                (unsigned long long)s.report_program, note);
    }
    if (offer && phase == IZ_RECOVERY_RESTORED && s.sdsaves)
        iz_return_snapshot_from_slot(s.slot, s.report_game, s.report_attempt, s.report_nonce, offer);
    return 0;
}

static int br_lfs_put_back(bool rollback) {
    return br_lfs_recover(rollback, NULL, NULL);
}

// A card error in any journal prevents recovery even if another journal is readable.
static int launch_recorded(void) {
    const struct { const char *path; int flag; } records[] = {
        {BR_LFS_STATE, BR_RECORD_ACTIVE}, {BR_LFS_STATE_PREVIOUS, BR_RECORD_PREVIOUS},
        {STATE, BR_RECORD_LAYERED}, {OLD_STATE, BR_RECORD_OLD}
    };
    const char *const other[] = {IZ_OTHER_LFS_RECORDS};
    struct stat status;
    if (!lstat(IZ_EXTERNAL_LFS_LOCK, &status))
        return S_ISREG(status.st_mode) ? IZ_EXTERNAL_LFS_BUSY : -1;
    if (errno != ENOENT) return -1;
    for (size_t i = 0; i < sizeof other / sizeof *other; ++i)
        if (!lstat(other[i], &status) || errno != ENOENT) return -1;
    int recorded = 0;
    for (size_t i = 0; i < sizeof records / sizeof records[0]; i++) {
        struct stat st;
        if (lstat(records[i].path, &st)) {
            if (errno != ENOENT) return -1;
        } else {
            if (!S_ISREG(st.st_mode)) return -1;
            recorded |= records[i].flag;
        }
    }
    return recorded;
}
int lfs_in_place(void) { return launch_recorded() != 0 || iz_return_pending() || iz_split_pending(); }
static const char *external_owner_notice(void) {
    const char *const local[] = {BR_LFS_STATE, BR_LFS_STATE_PREVIOUS, STATE, OLD_STATE,
                                 IZ_LFS_FILE_RETURN, IZ_LFS_SPLIT_RECORD, IZ_OTHER_LFS_RECORDS};
    struct stat status;
    for (size_t i = 0; i < sizeof local / sizeof *local; ++i) {
        if (!lstat(local[i], &status)) return IZ_MULTIPLE_LFS_NOTICE;
        if (errno != ENOENT) return "Cannot check local recovery records. Keep the donor closed.";
    }
    return IZ_EXTERNAL_LFS_NOTICE;
}
const char *lfs_external_recovery_notice(void) {
    struct stat status;
    return !lstat(IZ_EXTERNAL_LFS_LOCK, &status) && S_ISREG(status.st_mode) ? external_owner_notice() : NULL;
}

static bool restore_returned_exefs(const char *exefs, const char *home) {
    char claim[FS_MAX_PATH];
    if (snprintf(claim, sizeof claim, "%s", exefs) >= (int)sizeof claim) return false;
    char *suffix = strrchr(claim, '/');
    if (!suffix || strcmp(suffix, "/exefs")) return false;
    *suffix = 0;
    return iz_layered_return_game_sdk(exefs, claim) && stand_in_recover(exefs, home, claim);
}
int lfs_return_files(uint64_t donor, const char *home, int create, char *msg, size_t size) {
    if (lfs_in_place()) {
        const char *owner = lfs_external_recovery_notice();
        snprintf(msg, size, "%s", owner ? owner : "Another recovery is pending. Reopen BreRun to finish it first.");
        return -1;
    }
    return iz_return_begin(donor, home, create, restore_returned_exefs, msg, size) ? 0 : -1;
}

static int check_recovery_journals(char *msg, size_t size, BrRecoverySelection *selection) {
    const int recorded = selection->records;
    if (recorded == IZ_EXTERNAL_LFS_BUSY) {
        snprintf(msg, size, "%s", external_owner_notice());
        return -1;
    }
    if (recorded < 0) {
        snprintf(msg, size, "Conflicting or unreadable recovery records. Check both installations before continuing.");
        return -1;
    }
    BrLaunchState state;
    u64 current, old;
    const int brerun = state_read(&state);
    const int layered = legacy_state_donor(STATE, &current);
    const int legacy = legacy_state_donor(OLD_STATE, &old);
    if (brerun < 0 || layered < 0 || legacy < 0) {
        snprintf(msg, size, "A LayeredFS recovery journal could not be read. Files and saves were left in place.");
        if (brerun == 1) br_lfs_record_recovery(&state, IZ_RECOVERY_INCOMPLETE, msg);
        return -1;
    }
    if (!!(recorded & (BR_RECORD_ACTIVE | BR_RECORD_PREVIOUS)) != !!brerun ||
        !!(recorded & BR_RECORD_LAYERED) != !!layered || !!(recorded & BR_RECORD_OLD) != !!legacy ||
        ((recorded & BR_RECORD_ACTIVE) && state.journal_source != BR_RECORD_ACTIVE)) {
        snprintf(msg, size, "The recovery records changed. Keep the donor closed and retry.");
        return -1;
    }
    selection->checksum = state.journal_crc;
    if ((brerun && ((layered && state.folder == current) || (legacy && state.folder == old))) ||
        (layered && legacy && current == old)) {
        snprintf(msg, size, "Two LayeredFS recovery journals claim the same donor. Close the game and use the launcher that "
                 "started it to restore that donor. Files and saves were left in place.");
        if (brerun == 1) br_lfs_record_recovery(&state, IZ_RECOVERY_INCOMPLETE, msg);
        return -1;
    }
    if (brerun || layered || legacy) {
        const u64 active = folder_of(iz_other_running_program());
        if (active && ((brerun && (state.folder == active || folder_of(state.donor) == active ||
                                (state.report_nonce && (folder_of(state.report_donor) == active ||
                                                        folder_of(state.report_program) == active)))) ||
                       (layered && current == active) || (legacy && old == active))) {
            snprintf(msg, size, "%s", IZ_RECOVERY_DONOR_OPEN);
            return -1;
        }
    }
    return 0;
}

void lfs_hooks(void *context, void (*said)(void *, const char *), void (*copied)(void *, const char *)) {
    lfs_progress_context = context;
    lfs_said = said;
    lfs_copied = copied;
}

int lfs_put_back(char *msg, size_t size) {
    iz_queue_return_snapshot(NULL);
    msg[0] = 0;
    recovery_save_warning[0] = 0;
    br_stage("Checking recovery records on microSD");
    int recorded = launch_recorded();
    if (recorded >= 0 && iz_return_pending()) {
        if (recorded) {
            snprintf(msg, size, "Game file recovery and a launch record are both present. Resolve the conflicting records before continuing.");
            BrLaunchState state;
            if (state_read(&state) == 1) br_lfs_record_recovery(&state, IZ_RECOVERY_INCOMPLETE, msg);
            return -1;
        }
        if (!iz_return_resume(restore_returned_exefs, msg, size)) return -1;
        recorded = launch_recorded();
    }
    if (recorded < 0) {
        snprintf(msg, size, "%s", recorded == IZ_EXTERNAL_LFS_BUSY ? external_owner_notice() :
                 "Could not check the LayeredFS recovery journals on the SD card. Reopen BreRun to retry.");
        return -1;
    }
    if (!recorded) return iz_layered_language_restore(msg, size) && iz_split_restore(msg, size) ? 0 : -1;
    mkdir("sdmc:/switch", 0777);
    mkdir(KAIHEN_APP_ROOT, 0777);
    log_file = fopen(IZ_LFS_RESTORE_LOG, "w");
#ifdef IZ_NUP_VERSION
    say("NX2 BreRun %s | LayeredFS recovery\n", IZ_NUP_VERSION);
#endif
    BrRecoverySelection selection = {.records = recorded};
    if (check_recovery_journals(msg, size, &selection) < 0) {
        say("%s\n", msg);
        if (log_file) fclose(log_file), log_file = NULL;
        return -1;
    }
    const bool language_ok = iz_layered_language_restore(msg, size);
    const int now = launch_recorded();
    if (now != selection.records || iz_return_pending()) {
        snprintf(msg, size, "%s", now == IZ_EXTERNAL_LFS_BUSY ? external_owner_notice() :
                 "The recovery records changed. Keep the donor closed and retry.");
        say("%s\n", msg);
        if (log_file) fclose(log_file), log_file = NULL;
        return -1;
    }
    say("putting back what an earlier start moved\n");
    IzReturnSnapshot offer = {0};
    const int a = br_lfs_recover(false, &offer, &selection);
    const int b = a < 0 ? -1 : put_back();  // (nx2-layered's own: a game it left in a title's place)
    if (log_file) fclose(log_file), log_file = NULL;
    if (a < 0 || b < 0) {
        snprintf(msg, size, "Recovery stopped. %s Keep the donor closed. See " IZ_LFS_RESTORE_LOG,
                 a < 0 && selection.failed_step ? selection.failed_step : "Returning files from an earlier launcher.");
        return -1;
    }
    if (!iz_split_restore(msg, size)) return -1;
    if (recovery_save_warning[0]) {
        snprintf(msg, size, "%s", recovery_save_warning);
        return -1;
    }
    if (language_ok && offer.nonce) iz_queue_return_snapshot(&offer);
    return language_ok ? 0 : -1;
}

// ---------------------------------------------------------------- the donor
static const LfsGame *G;
static u64 host;
static char why[300];
static u64 need_save, need_journal;
static int save_first;

static int is_self(u64 d) { return folder_of(d) == folder_of(G->title); }

// The published module and the native Switch 2 variant have separate digests.
// Both use the same SAV1 and SAC1 session configuration format.
static const char sd_save_magic[16] = "NX2STANDIN-SAV1";
static const char sd_sac_magic[16] = "NX2STANDIN-SAC1";
static const u8 sd_module_sha256[32] = {
    0x2b, 0x3b, 0x35, 0x40, 0x16, 0xa0, 0xec, 0xd2, 0x65, 0x06, 0x7e, 0xdc, 0x89, 0x81, 0xf7, 0xdf,
    0xf1, 0xed, 0xcb, 0x31, 0x47, 0xe5, 0x0c, 0x6c, 0xe8, 0xb2, 0x48, 0x6e, 0x52, 0xf9, 0x2b, 0x3c
};
static const u8 sd_device_sha256[32] = {
    0x39, 0xfa, 0xff, 0x2a, 0x13, 0xda, 0xfe, 0xce, 0xdb, 0x41, 0x73, 0xc5, 0x04, 0xbf, 0x6a, 0x27,
    0x28, 0x48, 0x0e, 0x8a, 0xda, 0x07, 0x22, 0x18, 0x86, 0x81, 0xa9, 0xd8, 0x94, 0xce, 0xce, 0xf2
};
static const u8 sd_addon_sha256[32] = {
    0x00, 0x66, 0x60, 0x78, 0x6f, 0x9a, 0x2a, 0x27, 0xa4, 0xbc, 0x00, 0x38, 0x04, 0x9f, 0x48, 0x84,
    0x42, 0x37, 0x06, 0x97, 0x72, 0x04, 0x77, 0x10, 0xcb, 0xb9, 0xe3, 0xd1, 0x4c, 0x11, 0x13, 0x9f,
};
static u8 sd_module[0x20000];
static size_t sd_module_size, sd_config_offset, sd_sac_offset;
static bool sd_standin_available, sd_card_available;
static int standin_planned(u64 donor) {
    return sd_standin_available && !is_self(donor);
}
static int card_saves_planned(void) {
    return sd_card_available;
}
static int card_saves_for(u64 donor) {
    return card_saves_planned() && standin_planned(donor);
}

static u32 sd_word(const u8 *p) {
    u32 value;
    memcpy(&value, p, sizeof value);
    return value;
}

static bool sd_device_game(const LfsGame *game) {
    return game->kind == 2 && (game->title >> 56) == 4 && game->sdsaves && game->saves && *game->saves;
}

static bool sd_module_load(bool device, char *error, size_t capacity) {
    sd_module_size = sd_config_offset = sd_sac_offset = 0;
    size_t n;
    const IzAddonCatalog *addons = G && (G->kind == 1 || G->kind == 2) ? G->addons : NULL;
    const u8 *embedded = addons ? iz_embedded_addon_standin(&n) : device ? iz_embedded_device_standin(&n) : iz_embedded_standin(&n);
    bool ok = embedded && n >= 0x100 && n < sizeof sd_module;
    if (!ok) {
        snprintf(error, capacity, "The embedded save module is incomplete. Replace the BreRun NRO.");
        return false;
    }
    memcpy(sd_module, embedded, n);
    u8 module_digest[32];
    sha256CalculateHash(module_digest, sd_module, n);
    ok = ok && !memcmp(module_digest, addons ? sd_addon_sha256 : device ? sd_device_sha256 : sd_module_sha256, sizeof module_digest) &&
        !memcmp(sd_module, "NSO0", 4) && !(sd_word(sd_module + 0xc) & 7);
    size_t previous = 0x100;
    for (unsigned k = 0; ok && k < 3; ++k) {
        const u32 at = sd_word(sd_module + 0x10 + 16 * k);
        const u32 bytes = sd_word(sd_module + 0x18 + 16 * k);
        const u32 stored = sd_word(sd_module + 0x60 + 4 * k);
        ok = at >= previous && at <= n && bytes && bytes == stored && bytes <= n - at;
        if (!ok) break;
        u8 digest[32];
        sha256CalculateHash(digest, sd_module + at, bytes);
        ok = !memcmp(digest, sd_module + 0xa0 + 32 * k, sizeof digest);
        previous = at + bytes;
        if (k == 2) {
            for (size_t p = at; p + 16 + 0x200 + 8 <= previous; ++p) {
                if (memcmp(sd_module + p, sd_save_magic, sizeof sd_save_magic)) continue;
                if (sd_config_offset) { ok = false; break; }
                sd_config_offset = p + 16;
            }
            for (size_t p = at; p + 16 + 8 + 192 * 8 <= previous; ++p) {
                if (memcmp(sd_module + p, sd_sac_magic, sizeof sd_sac_magic)) continue;
                if (sd_sac_offset) { ok = false; break; }
                sd_sac_offset = p + 16;
            }
        }
    }
    if (!ok || !sd_config_offset || !sd_sac_offset) {
        snprintf(error, capacity, "The embedded save module failed verification. Replace the BreRun NRO.");
        return false;
    }
    if (addons) {
        const size_t start = sd_word(sd_module + 0x30);
        const size_t length = sd_word(sd_module + 0x38);
        if (!iz_addon_configure(sd_module + start, length, G->title, addons)) {
            snprintf(error, capacity, "The embedded add-on provider could not be configured.");
            return false;
        }
        say("DLC: %u prepared images for this game\n", addons->count);
    }
    sd_module_size = n;
    return true;
}

// Ask the active services, not files bearing a kaiHEN version on the card.
// The game opens this same chain on a fresh RO session after the menu exits.
static Result sd_host_probe(void) {
    Handle handle = INVALID_HANDLE;
    Result rc = smGetServiceOriginal(&handle, smEncodeName("ldr:ro"));
    if (R_FAILED(rc)) return rc;
    Service ro, hen = {0}, root = {0};
    FsFileSystem sd = {0};
    serviceCreate(&ro, handle);
    const u64 pid = 0;
    rc = serviceDispatchIn(&ro, 65019, pid, .in_send_pid = true,
        .in_num_handles = 1, .in_handles = {CUR_PROCESS_HANDLE});
    if (R_SUCCEEDED(rc)) {
        rc = serviceDispatchIn(&ro, RO_GET_HOMEBREW_SESSION, pid, .in_send_pid = true,
            .out_handle_attrs = {SfOutHandleAttr_HipcCopy}, .out_handles = &handle);
        if (R_SUCCEEDED(rc)) serviceCreate(&hen, handle);
    }
    if (R_SUCCEEDED(rc)) {
        rc = serviceDispatch(&hen, 16, .out_handle_attrs = {SfOutHandleAttr_HipcCopy}, .out_handles = &handle);
        if (R_SUCCEEDED(rc)) serviceCreate(&root, handle);
    }
    if (R_SUCCEEDED(rc))
        rc = serviceDispatch(&root, 18, .out_num_objects = 1, .out_objects = &sd.s);
    if (R_SUCCEEDED(rc)) {
        FsDirEntryType type;
        rc = fsFsGetEntryType(&sd, "/", &type);
    }
    if (serviceIsActive(&sd.s)) fsFsClose(&sd);
    if (serviceIsActive(&root)) serviceClose(&root);
    if (serviceIsActive(&hen)) serviceClose(&hen);
    serviceClose(&ro);
    return rc;
}

static bool sd_slot_valid(const LfsGame *g) {
    if (!g->saves || !g->data || strncmp(g->saves, "sdmc:/", 6) || !g->title ||
        strlen(g->saves) >= 256 || strpbrk(g->saves + 6, "\\:\t\r\n")) return false;
    const size_t parent = strlen(g->data);
    if (strncmp(g->saves, g->data, parent) || strncmp(g->saves + parent, "/saves/", 7) ||
        !iz_layered_slot_number(g->saves + parent + 7)) return false;
    for (const char *p = g->saves + 6; *p;) {
        const size_t n = strcspn(p, "/");
        if (!n || (n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) return false;
        p += n;
        if (*p) ++p;
    }
    return true;
}

static int sd_free_slot(const char *home) {
    char stub[400], module[400], aside[400];
    struct stat st;
    // Native Switch 2 Loader stops at the first missing subsdk. Keep the
    // staged sequence contiguous even on hosts that do not renumber it.
    const bool native = G->kind == 2 && (G->title >> 56) == 4;
    for (int i = 0; i < 10; ++i) {
        const int k = native ? i : 9 - i;
        if (snprintf(stub, sizeof stub, "%s/exefs/subsdk%d.stub", home, k) >= (int)sizeof stub ||
            snprintf(module, sizeof module, "%s/exefs/subsdk%d", home, k) >= (int)sizeof module ||
            snprintf(aside, sizeof aside, "%s.nx2", stub) >= (int)sizeof aside) return -1;
        if (native) {
            if (listed_path(aside) != 0) return -1;
            if (!lstat(module, &st)) {
                if (!S_ISREG(st.st_mode) || st.st_size <= 0 || listed_path(stub) != 0) return -1;
                continue;
            }
            if (errno != ENOENT) return -1;
            return !lstat(stub, &st) && S_ISREG(st.st_mode) && !st.st_size ? k : -1;
        }
        if (!lstat(stub, &st) && S_ISREG(st.st_mode) && !st.st_size &&
            listed_path(module) == 0 && listed_path(aside) == 0) return k;
    }
    return -1;
}

static bool sd_layered_ready(const LfsGame *game, char *error, size_t capacity) {
    LfsSupport support = iz_path_observe(game->paths_grant);
    if (support.usable && support.protocol >= 14)
        return true;
    snprintf(error, capacity, "Direct SD saves require active LayeredFS with module support. LayeredFS is disabled or could not be verified.");
    return false;
}

// Keep the options independent. An unavailable or
// inapplicable module uses the existing save swap/restore route. A damaged
// module is never staged, and preparation errors after staging still abort.
static bool sd_preflight(const LfsGame *g, char *error, size_t capacity, bool launch) {
    sd_standin_available = sd_card_available = false;
    if (capacity) error[0] = 0;
    // A Direct import can have a plain ExeFS with no markers for unused
    // donor modules. Preview must predict the same slot without writing.
    int stubs = 0;
    if (g->kind == 2 && (g->title >> 56) == 4 && g->content_bytes && !g->external && !g->romfs_source) {
        stubs = iz_loose_subsdk(g->home, g->title, launch);
        if (stubs < 0 || (launch && stubs && sd_free_slot(g->home) < 0)) {
            snprintf(error, capacity, "Could not verify the loose Switch 2 ExeFS. Check subsdk files and free space. No donor was changed.");
            say("%s\n", error);
            return false;
        }
        if (launch && stubs) say("Switch 2 loose ExeFS: added and verified %d missing subsdk markers\n", stubs);
    }
    if (!g->standin || g->kind == 4) return true;
    char reason[400];
    const bool device = sd_device_game(g);
    if (!sd_module_load(device, device || g->addons ? error : reason, device || g->addons ? capacity : sizeof reason)) {
        if (device || g->addons) return false;
        say("stand-in unavailable: %s; normal save route\n", reason);
        br_display_copy(error,capacity,reason);
        return true;
    }
    if ((launch || !stubs) && sd_free_slot(g->home) < 0) {
        say("stand-in unavailable: no free subsdk stub; normal save route\n");
        snprintf(error, capacity, "This game's prepared files have no free slot for the save module.");
        return !g->addons;
    }
    sd_standin_available = true;
    if (!g->sdsaves || !g->saves || !g->saves[0]) return true;
    if (!sd_slot_valid(g)) {
        snprintf(error, capacity, "The save slot path is invalid or too long. The game was not started.");
        return false;
    }
    if (!sd_layered_ready(g, reason, sizeof reason)) {
        say("SD saves unavailable: %s; normal save route\n", reason);
        br_display_copy(error,capacity,reason);
        return true;
    }
    const Result rc = sd_host_probe();
    if (R_FAILED(rc)) {
        say("SD saves unavailable (RO/HEN/SD probe %x); normal save route\n", rc);
        snprintf(error, capacity, "The active host could not open the microSD save route (0x%x).", rc);
        return true;
    }
    sd_card_available = true;
    return true;
}

static bool sd_prepare_slot(const LfsGame *g, char *error, size_t capacity) {
    struct stat st;
    if (mkdir(g->saves, 0777) && errno != EEXIST) goto failed;
    if (lstat(g->saves, &st) || !S_ISDIR(st.st_mode)) goto failed;
    char path[350];
    snprintf(path, sizeof path, "%s/.brerun-probe-%016llx", g->saves, (unsigned long long)g->attempt);
    const int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) goto failed;
    const u32 value = 0x42525344;
    bool ok = write(fd, &value, sizeof value) == sizeof value && !fsync(fd);
    if (close(fd)) ok = false;
    if (unlink(path)) ok = false;
    if (ok) return true;
failed:
    snprintf(error, capacity, "The microSD save slot could not be created and flushed. Check free space and card access. The game was not started.");
    return false;
}

// The existing restoration journal owns the temporary file from the stub rename onward.
static bool stage_session_module(const char *at, int k, const u8 *data, size_t count) {
    if (!at || !data || !count || k < 0 || k > 9 || strlen(at) > 370) return false;
    char stub[400], aside[400], module[400];
    snprintf(stub, sizeof stub, "%s/exefs/subsdk%d.stub", at, k);
    snprintf(aside, sizeof aside, "%s/exefs/subsdk%d.stub.nx2", at, k);
    snprintf(module, sizeof module, "%s/exefs/subsdk%d", at, k);
    if (listed_path(aside) != 0 || listed_path(module) != 0 || rename(stub, aside)) return false;
    const int fd = open(module, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return false;
    bool ok = write(fd, data, count) == (ssize_t)count && !fsync(fd);
    if (close(fd)) ok = false;
    FILE *check = ok ? fopen(module, "rb") : NULL;
    if (!check) ok = false;
    if (check) {
        u8 buf[1024];
        for (size_t offset = 0; ok && offset < count;) {
            const size_t left = count - offset;
            const size_t n = left < sizeof buf ? left : sizeof buf;
            ok = fread(buf, 1, n, check) == n && !memcmp(buf, data + offset, n);
            offset += n;
        }
        ok = ok && fgetc(check) == EOF && !ferror(check);
        if (fclose(check)) ok = false;
    }
    return ok;
}

static bool arm32_overlay(const char *at, bool write_module, char *error, size_t capacity) {
    static const u8 expected[32] = {
        0xbe,0x39,0xe8,0x45,0x18,0x50,0x8c,0x38,0x39,0xf3,0x8c,0xaf,0x7b,0xcc,0xa1,0xf1,
        0x05,0xfe,0x6d,0x65,0xae,0xc6,0xd4,0x04,0x2b,0x85,0x82,0x58,0xf0,0x0b,0xcd,0x48
    };
    size_t n;
    const u8 *data = iz_embedded_overlay32(&n);
    u8 digest[32];
    if (!data || n != BR_OVERLAY32_BYTES) goto damaged;
    sha256CalculateHash(digest, data, n);
    if (memcmp(digest, expected, sizeof digest)) goto damaged;
    int k = sd_free_slot(at);
    if (k < 0 || (write_module && !stage_session_module(at, k, data, n))) {
        snprintf(error, capacity, "Cannot stage the 32-bit overlay. Check free space or turn In-game menu off.");
        return false;
    }
    if (write_module) say("32-bit overlay verified in subsdk%d. Save handling unchanged.\n", k);
    return true;
damaged:
    snprintf(error, capacity, "The 32-bit overlay failed verification. Replace the NRO or turn In-game menu off.");
    return false;
}

static bool sd_inject(const char *at, u64 donor, const char *saves, char *error, size_t capacity) {
    const u64 program = switch2_program(G->kind, G->title, donor);
    const bool device = saves && sd_device_game(G) && (program >> 56) == 4 && !is_self(donor);
    if (device && (!sd_slot_valid(G) || strcmp(saves, G->saves))) {
        snprintf(error, capacity, "The Switch 2 save slot changed. Reopen this game.");
        return false;
    }
    if (!sd_module_load(device, error, capacity)) return false;
    const int k = sd_free_slot(at);
    if (k < 0) {
        snprintf(error, capacity, "No verified free slot remains for the upstream module. The game was not started.");
        return false;
    }
    memset(sd_module + sd_config_offset, 0, 0x200 + 8);
    if (saves) {
        memcpy(sd_module + sd_config_offset, saves + 5, strlen(saves + 5));
        memcpy(sd_module + sd_config_offset + 0x200, &G->title, 8);
    }
    // Use the upstream SAC configuration, including its empty list when donor
    // metadata is unavailable. The upstream module retains its own SM behavior.
    const char *allowed = title_services(program);
    u32 count = 0;
    memset(sd_module + sd_sac_offset + 8, 0, 192 * 8);
    for (const char *c = allowed ? allowed : ""; *c && count < 192;) {
        while (*c == ' ') c++;
        const size_t n = strcspn(c, " ");
        if (n && n <= 8) memcpy(sd_module + sd_sac_offset + 8 + 8 * count++, c, n);
        c += n;
    }
    memcpy(sd_module + sd_sac_offset, &count, sizeof count);
    if (!stage_session_module(at, k, sd_module, sd_module_size)) goto failed;
    if (device)
        say("Switch 2 save module: subsdk%d, %u donor services; account saves %s; shared save %s/device\n",
            k, (unsigned)count, saves, saves);
    else
        say("upstream stand-in: subsdk%d, %u donor services; account saves %s\n",
            k, (unsigned)count, saves ? saves : "use the normal save route");
    return true;
failed:
    // The .stub.nx2 marker lets the existing recovery path undo a partial write.
    snprintf(error, capacity, "The upstream module could not be staged and verified. The game was not started; restoring its files.");
    return false;
}

// Prefer the game's binary metadata. Prepared nx2-layered folders may keep only its
// requirements in direct.txt. Never substitute text for an unreadable or damaged binary.
static u32 game_srs, game_stack, game_gpu;
static int game_srs_known;
static char game_sac[1024];
static void game_npdm(void) {
    game_stack = 0, game_srs = 0, game_gpu = 0, game_srs_known = 0, game_sac[0] = 0;
    char p[300];
    if (snprintf(p, sizeof p, "%s/exefs/main.npdm", G->home) >= (int)sizeof p) return;
    FILE *f = fopen(p, "rb");
    if (!f) {
        if (errno != ENOENT || snprintf(p, sizeof p, "%s/direct.txt", G->home) >= (int)sizeof p) return;
        f = fopen(p, "r");
        if (!f) return;
        IzDirectRequirements manifest;
        iz_read_direct_requirements(f, &manifest);
        const int failed = ferror(f);
        fclose(f);
        if (failed) return;
        if (manifest.stack_known) game_stack = manifest.stack_bytes;
        if (manifest.gpu_known) game_gpu = manifest.gpu_bytes;
        game_srs = manifest.resource_bytes;
        game_srs_known = manifest.resource_known;
        snprintf(game_sac, sizeof game_sac, "%s", manifest.services);
        if (G->kind == 4 && manifest.aspace >= 0) lfs_aspace = manifest.aspace;
        if (manifest.resource_known) say("direct.txt: system resource size %u bytes\n", (unsigned)game_srs);
        if (manifest.stack_known) say("direct.txt: requested main thread stack %u bytes\n", (unsigned)manifest.stack_bytes);
        if (manifest.gpu_known) say("direct.txt: requested graphics memory %u bytes\n", (unsigned)game_gpu);
        return;
    }
    static u8 d[0x10000];
    const size_t n = fread(d, 1, sizeof d, f);
    int failed = ferror(f);
    if (fclose(f)) failed = 1;
    if (failed || n < 0x80 || memcmp(d, "META", 4)) return;
    memcpy(&game_stack, d + 0x1c, 4);
    memcpy(&game_srs, d + 0x14, 4);
    memcpy(&game_gpu, d + 0x10, 4);
    if (game_gpu % 4096) game_gpu = 0;
    game_srs_known = 1;
    npdm_services(d, n);
    snprintf(game_sac, sizeof game_sac, "%s", npdm_sac_last);
    npdm_sac_last[0] = 0;
}
// The services the game uses that the title doesn't allow its process (it runs with the title's main.npdm), into out; how many.
// 0 when either list isn't known, and for the game itself. ngc:u isn't needed with the name filter's stand-in.
static int standin_covers(const char *n) {
    static const char *const core[] = {"nv", "vi:", "dispdrv", "gsv", "hid", "fsp", "applet", "aud", "ldr", "sm:", "lm", "apm",
                                       "set", "time", "pl:", "ro:", "pm:"};
    for (size_t k = 0; k < sizeof core / sizeof *core; k++)
        if (!strncmp(n, core[k], strlen(core[k]))) return 0;
    const char *colon = strchr(n, ':');
    static const char *const first[] = {":a", ":s", ":sys", ":m", ":r"};
    for (size_t k = 0; colon && k < sizeof first / sizeof *first; k++)
        if (!strcmp(colon, first[k])) return 0;
    return 1;
}
// The title's services, and those of the game's ("name " each) that the stand-in answers: what the services warning takes as
// allowed when the stand-in goes in. out is the list.
static const char *standin_allowed(const char *allowed, const char *game, char *out, size_t size) {
    snprintf(out, size, "%s", allowed ? allowed : "");
    for (const char *c = game; *c;) {
        while (*c == ' ') c++;
        const size_t n = strcspn(c, " ");
        char name[16];
        if (n && n < sizeof name) {
            memcpy(name, c, n), name[n] = 0;
            const size_t used = strlen(out);
            if (standin_covers(name) && used + n + 2 < size) snprintf(out + used, size - used, " %s", name);
        }
        c += n;
    }
    return out;
}

static int game_services_missing(u64 donor, char *out, size_t size) {
    out[0] = 0;
    if (is_self(donor) || !game_sac[0]) return 0;
    const char *allowed = title_services(switch2_program(G->kind, G->title, donor));
    if (!allowed) return 0;
    static char with_ngc[1100];
    char ngc_sdk[300];
    snprintf(ngc_sdk, sizeof ngc_sdk, "%s/ngc-sdk.nso", G->home);
    if (G->ngc && exists(ngc_sdk)) snprintf(with_ngc, sizeof with_ngc, "%s ngc:u ", allowed), allowed = with_ngc;
    static char with_standin[1400];
    if (standin_planned(donor)) allowed = standin_allowed(allowed, game_sac, with_standin, sizeof with_standin);
    return services_missing(game_sac, allowed, out, size);
}
static int allowed(u64 d, int prefer) {
    if (!listed(d)) return 0;
    const u64 program = switch2_program(G->kind, G->title, d);
    if (program != d && G->mode == MODE_CURRENT && folder_of(live_program_id) != folder_of(program)) return 0;
    const int matches = program == d ? of_kind(G->kind, d, prefer) : !is_self(program) && srs_fits(program);
    return matches && (G->self || !is_self(d)) &&
           (card_saves_planned() || !save_first || is_self(d) || save_fits(d, need_save, need_journal));
}
static u64 a_card(void) {
    for (int pass = 0; pass < (G->kind == 3 ? 2 : 1); pass++)
        for (int k = 0; k < lfs_n; k++)
            if (allowed(lfs_ids[k], pass == 0) && on_card(lfs_ids[k]) && !usable(lfs_ids[k])) return lfs_ids[k];
    for (int pass = 0; pass < (G->kind == 3 ? 2 : 1); pass++)
        for (int k = 0; k < lfs_n; k++)
            if (allowed(lfs_ids[k], pass == 0) && !usable(lfs_ids[k])) return lfs_ids[k];
    return 0;
}
// Keep this independent of the diagnostic cache. Only a fresh read of the exact
// native title, before its folder is staged, can supply a launch-time template.
static u8 native_memory_file[sizeof donor_image];
static int donor_fit(u64 id);
static size_t prepare_native_resources(const LfsGame *g, u64 run, u64 donor, int missing_card,
                                       const char **error, bool *use_defaults) {
    *use_defaults = false;
    *error = g->gpu_mib ? "The selected graphics memory override is unavailable." : NULL;
    if (!g->native_resources || g->gpu_mib > UINT32_MAX >> 20 || (!game_srs && !game_stack && !game_gpu && !g->gpu_mib)) return 0;
    const u32 gpu = g->gpu_mib ? (u32)g->gpu_mib << 20 : game_gpu;
    // GPU requirements cannot be compared against the cached stack/SRS fit.
    // If the fresh descriptor is unavailable, do not claim that they were applied.
    // The installed copy can be older than the prepared game. Its identity alone
    // does not prove that its original memory settings satisfy the newer copy.
    const bool required = gpu != 0 || is_self(donor);
    *error = NULL;
    if (missing_card) {
        if (required) *error = "Insert the selected donor's game card or choose another installed donor.";
        return 0;
    }
    char guest_exefs[300];
    if (snprintf(guest_exefs, sizeof guest_exefs, "%s/exefs", g->home) >= (int)sizeof guest_exefs ||
        !is_dir(guest_exefs)) {
        if (required) *error = "The prepared game's ExeFS folder is unavailable. Check the game files.";
        return 0;
    }
    live_donor_bytes = 0;
    npdm_id_now = run;
    npdm_revision_now = donor_revision(run);
    IzDonorAccess access;
    int flags = npdm_by_loader(run, &access);
    npdm_id_now = 0;
    if (flags < 0 || !live_donor_bytes || !iz_native_resource_descriptor_valid(donor_image, live_donor_bytes, run)) {
        // A native title can be installed but unavailable to a pre-launch
        // CodeFS query (2002-1004). Leave memory allocation to the system.
        // Never substitute a cached descriptor or one from a different game.
        if (g->kind == 2 && (g->title >> 56) == 4 && run == donor && is_native(donor) &&
            !is_self(donor) && flags < 0 && !live_donor_bytes && !access.opened && access.unavailable_storages) {
            int storages = 0;
            if (lfs_where(donor, &storages) == 1 && storages > 0 && storages < 16 &&
                (access.unavailable_storages & (1u << storages))) {
                if (g->gpu_mib) {
                    *error = "Donor settings unavailable (2002-1004). Set Graphics memory to Auto or choose another donor.";
                } else if (donor_fit(donor) == IZ_DONOR_MEMORY_SMALL) {
                    *error = "The donor's stack or system reserve is too small. Choose another native Switch 2 donor.";
                } else {
                    *use_defaults = true;
                    say("Donor %016llx, storage %d: CodeFS unavailable before launch (2002-1004). "
                        "Using system defaults. Memory fit unconfirmed.\n", (unsigned long long)donor, storages);
                }
                return 0;
            }
        }
        if (required || (g->kind == 2 && (access.opened || live_donor_bytes)))
            *error = "Could not read or verify the donor's main.npdm. Choose another installed donor.";
        return 0;
    }
    memcpy(native_memory_file, donor_image, live_donor_bytes);
    const bool changed = iz_native_resource_sizes(native_memory_file, live_donor_bytes, run, game_srs, game_stack, gpu, g->gpu_mib != 0);
    const u32 effective_gpu = donor_word(native_memory_file + 0x10);
    const bool failed = (g->gpu_mib ? gpu != effective_gpu : effective_gpu && gpu > effective_gpu) ||
        (is_self(donor) && ((!(game_srs % 4096) && game_srs > donor_word(native_memory_file + 0x14)) ||
                           (!(game_stack % 4096) && game_stack > donor_word(native_memory_file + 0x1c))));
    if (failed) *error = "The donor's memory settings do not meet the game's requirements. Choose another donor.";
    if (!failed && g->kind == 2 && (g->title >> 56) == 4 && run == donor && is_native(donor) && !is_self(donor)) {
        // Even when the donor already fits, do not publish a different
        // game's descriptor in its ExeFS. Reuse the journalled default
        // route and return the original file on recovery.
        *use_defaults = !changed;
        say("Verified live donor %016llx: stack %u KiB, system reserve %u KiB, graphics %u MiB. %s\n",
            (unsigned long long)run, (unsigned)(donor_word(donor_image + 0x1c) >> 10),
            (unsigned)(donor_word(donor_image + 0x14) >> 10), (unsigned)(donor_word(donor_image + 0x10) >> 20),
            changed ? "Preparing memory settings." : "Using the original donor settings.");
    }
    return !failed && changed ? live_donor_bytes : 0;
}

static bool launch_host_ready(const LfsGame *g) {
    LfsSupport live;
    lfs_support(&live);
    return iz_path_same_host(g->launch_host, iz_path_host(&live)) &&
        (!g->gpu_mib || iz_gpu_override_available(&live));
}

static int donor_resources(u64 id, u32 required_srs, u32 required_stack) {
    if (!required_stack && !required_srs) return IZ_DONOR_MEMORY_UNKNOWN;
    const u64 actual = run_id(id);
    int64_t srs = -1, stack = -1;
    if (npdm_flags(actual) >= 0) {
        for (int i = 0; i < npdm_n; ++i) {
            if (npdm_ids[i] == actual) { srs = npdm_srs[i]; stack = npdm_stack[i]; break; }
        }
    }
    return iz_donor_memory_fit(required_srs, required_stack, srs, stack);
}

static int donor_fit(u64 id) {
    if ((!game_stack && !game_srs) || is_self(id)) return IZ_DONOR_MEMORY_FITS;
    return donor_resources(switch2_program(G->kind, G->title, id), game_srs, game_stack);
}

static int donor_available(u64 home, u64 program);

static u64 pick_ready(int prefer) {
    // Preserve the host-first and self-last order for equally suitable titles.
    // Random mode samples uniformly among the best eligible candidates.
    const int random = G->mode == MODE_RANDOM;
    int best = -1, count = 0;
    u64 selected = 0;
    for (int i = -1; i <= lfs_n; ++i) {
        const int edge = i < 0 || i == lfs_n;
        const u64 id = i < 0 ? host : i == lfs_n ? G->title : lfs_ids[i];
        if (edge && (random || !id || !has(id))) continue;
        if (!edge && !random && (id == host || is_self(id))) continue;
        if (i == lfs_n && id == host) continue;
        if (!allowed(id, prefer)) continue;
        const u64 program = switch2_program(G->kind, G->title, id);
        if (!donor_available(id, program)) continue;
        const int rank = donor_fit(id);
        // A low-resource Edition skipped as the running game must not come
        // back as the sole candidate on a later pass.
        if (program != id && rank == IZ_DONOR_MEMORY_SMALL) continue;
        if (rank > best) { best = rank; count = 0; }
        if (rank != best) continue;
        ++count;
        if (count == 1 || (random && randomGet64() % (u64)count == 0)) selected = id;
        if (!random && best == IZ_DONOR_MEMORY_FITS) break;
    }
    if (selected && random) say("at random, of %d equally suitable title(s)\n", count);
    return selected;
}

static u64 pick(void) {
    const int passes = G->kind == 3 ? 2 : 1;
    // read_host() already resolves a live Edition program to its HOME record.
    // Only the preview may prefer it. The launch rechecks that exact donor.
    if (G->prefer_running && lfs_native_switch2(G->title, G->kind)) {
        const char *reason = NULL;
        if ((live_program_id >> 56) != 4) reason = "no running Switch 2 program";
        else if (!host || !has(host)) reason = "no matching HOME record";
        else if (is_self(host)) reason = "this is the guest's own installed copy";
        else if (!allowed(host, 1)) reason = "not a compatible first choice";
        else if (!donor_available(host, switch2_program(G->kind, G->title, host))) reason = "content unavailable";
        else if (donor_fit(host) == IZ_DONOR_MEMORY_SMALL) reason = "stack or system reserve below the guest request";
        if (!reason) {
            say("Using the compatible running Switch 2 title %016llx.\n", (unsigned long long)host);
            return host;
        }
        say("Automatic: skipped current title %016llx (%s).\n", (unsigned long long)host, reason);
    }
    if (G->mode == MODE_CURRENT || G->mode == MODE_TITLE) {
        const u64 d = G->mode == MODE_CURRENT ? host : G->chosen;
        const char *what = G->mode == MODE_CURRENT ? "The title the homebrew menu was opened over" : "The title chosen in the game's options";
        if (!d || !has(d)) {
            snprintf(why, sizeof why, "%s isn't one this console lists. Choose another in the game's options.", what);
            return 0;
        }
        if (!allowed(d, 0)) {
            const u64 program = switch2_program(G->kind, G->title, d);
            if (is_self(program)) snprintf(why, sizeof why, "%s is the game itself, which its options say it may not replace.", what);
            else if (!srs_fits(program))
                snprintf(why, sizeof why, "%s keeps %lld KB of system memory for a game's process, and %s needs %u KB: in its place it "
                         "would close as it starts. Choose a title that keeps as much, or turn Whole RomFS on (a kaiHEN fork).", what,
                         title_srs(program) >> 10, G->name, (unsigned)(lfs_srs >> 10));
            else snprintf(why, sizeof why, "%s is classified as %s. %s %s Choose another donor in the game's options.",
                          what, kind_of_title(d), G->name, kind_rule(G->kind));
            return 0;
        }
        return d;
    }
    for (save_first = 1; save_first >= 0; save_first--) {
        for (int pass = 0; pass < passes; ++pass) {
            const u64 id = pick_ready(pass == 0);
            if (id) { save_first = 0; return id; }
        }
    }
    save_first = 0;
    const u64 card = a_card();
    if (!card && G->kind == 2 && (G->title >> 56) == 4)
        snprintf(why, sizeof why, "No compatible Switch 2 game or verified Edition is ready. Check Donor or insert a compatible game card.");
    else if (!card)
        snprintf(why, sizeof why, "This console has no title to run it in place of: it runs in place of %s%s. Insert any such game card "
                 "and start it once from HOME (the console then knows it), or install such a game.",
                 G->kind == 1 ? "a compatibility-mode title" : G->kind == 2 ? "a native title"
                 : G->kind == 4 ? "a 32-bit compatibility-mode title with the same address space"
                 : "an enhanced edition or a 64-bit Switch title",
                 G->self ? "" : " other than the game itself");
    return card;
}

static u64 read_host(void) {
    const u64 h = live_program_id;
    // Keep the installed application record for donor selection and saves.
    return (h >> 56) == 0x04 && has(base01(h)) ? base01(h) : h;
}

static void log_launch_host(void) {
    say("Running program ID: %016llx | HOME application used for donor selection: %016llx\n",
        (unsigned long long)live_program_id, (unsigned long long)host);
}

uint64_t lfs_host_title(void) {
    u64 h = 0;
    /* Keep the live Program ID. Donor selection also has a normalized title ID. */
    return R_SUCCEEDED(svcGetInfo(&h, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0)) ? h : 0;
}

int lfs_donor_available(uint64_t id) {
    if (R_FAILED(nsInitialize())) return -1;
    titles_read();
    lfs_host = read_host();
    asked_n = 0;
    const int available = has(id) && usable(id);
    nsExit();
    return available;
}

#include "lfs_catalog.h"

#include "../donor_menu.inc"

BrDonorReading lfs_measure_donor(int kind, uint64_t game, uint64_t title, int refresh) {
    BrDonorReading r = {.attempted = 1};
    if (!title || R_FAILED(nsInitialize())) return r;
    if (refresh) {
        br_last_list.count = 0;
        titles_read();
        lfs_host = read_host();
        asked_n = 0;
    }
    const u64 program = switch2_program(kind, game, title);
    if (program && (!refresh || donor_available(title, program))) {
        const u64 id = run_id(program);
        if (!refresh || npdm_flags(id) >= 0) {
            for (int i = 0; i < npdm_n; ++i) {
                if (npdm_ids[i] != id || npdm_generation[i] != donor_generation || npdm_val[i] < 0) continue;
                r.measured = 1;
                r.reserve = npdm_srs[i];
                r.stack = npdm_stack[i];
                break;
            }
        }
    }
    nsExit();
    return r;
}

int lfs_titles(int kind, int aspace, uint64_t game, int self, int available_only, int require_known_bits, uint64_t excluded,
               uint64_t *ids, char (*names)[80], LfsStartupUser *users, int max, const LfsPreview *preview) {
    if (R_FAILED(nsInitialize())) return -1;
    titles_read();
    lfs_host = read_host();
    asked_n = 0;
    lfs_aspace = aspace;
    lfs_self = require_known_bits ? 0 : game;
    lfs_by_hand = !require_known_bits;
    lfs_srs = 0;
    if (preview && users && lfs_native_switch2(game, kind)) {
        const int count = switch2_catalog(kind, game, self, excluded, ids, names, users, max, preview);
        nsExit();
        return count;
    }
    int n = 0;
    for (int pass = 0; pass < (kind == 3 ? 2 : 1); pass++)
        for (int k = 0; k < lfs_n && n < max; k++) {
            const u64 d = lfs_ids[k];
            if (d == excluded) continue;
            if (!listed(d)) continue;
            if (kind == LFS_SWITCH1_CANDIDATES) {
                if (!is_compat(d)) continue;
            } else if (!of_kind(kind, d, pass == 0) || (pass == 1 && of_kind(kind, d, 1))) continue;
            if (!self && folder_of(d) == folder_of(game)) continue;
            if (available_only && !usable(d)) continue;
            ids[n] = d;
            name_and_user_of(d, names[n], sizeof names[n], users ? &users[n] : NULL);
            if (!names[n][0]) snprintf(names[n], sizeof names[n], "%016llx", (unsigned long long)d);
            n++;
        }
    nsExit();
    return n;
}

// ---------------------------------------------------------------- the saves (launcher.c's swap_in, with the slot's folder given)
// This one-time copy is separate from the verified current/ backup used by swap_in.
// Never infer its completeness from the existence of the donor directory: old
// releases could leave that directory empty after an interrupted first copy.
static bool original_backup_valid(const char *original, u64 donor) {
    SaveRoster roster = {0};
    if (save_directory(original) != 1 ||
        !save_roster_read(original, &roster, SAVE_ROSTER_VERIFIED_PREPARATION)) return false;
    for (unsigned i = 0; i < roster.count; ++i) {
        const SaveAllocation *saved = &roster.users[i];
        if (!saved->allocation || folder_of(saved->application) != folder_of(donor) ||
            (!saved->uid.uid[0] && !saved->uid.uid[1])) return false;
        for (unsigned j = 0; j < i; ++j)
            if (!memcmp(&saved->uid, &roster.users[j].uid, sizeof saved->uid)) return false;
        FsSaveDataInfo user = {.uid = saved->uid};
        char path[192];
        if (!user_dir(path, sizeof path, original, &user)) return false;
        if (copy_verified_save(NULL, path, roster.digests[i])) return false;
    }
    DIR *dir = opendir(original);
    if (!dir) return false;
    unsigned seen = 0;
    bool valid = true;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) valid = false;
            break;
        }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..") || !strcmp(entry->d_name, "users")) continue;
        bool known = false;
        for (unsigned i = 0; i < roster.count; ++i) {
            char name[33];
            snprintf(name, sizeof name, "%016llx%016llx", (unsigned long long)roster.users[i].uid.uid[1],
                     (unsigned long long)roster.users[i].uid.uid[0]);
            if (!strcmp(entry->d_name, name)) known = true;
        }
        if (!known) valid = false;
        ++seen;
    }
    if (closedir(dir)) valid = false;
    return valid && seen == roster.count;
}

static bool original_backup_stage(char *path, size_t room, const char *top) {
    const uint64_t seed = ((uint64_t)time(NULL) << 16) ^ (uint64_t)getpid();
    for (unsigned i = 0; i < 64; ++i) {
        const int length = snprintf(path, room, "%s/.original-v1.pending-%016llx-%02u", top,
                                    (unsigned long long)seed, i);
        if (length < 0 || (size_t)length >= room) return false;
        if (!mkdir(path, 0777)) return true;
        if (errno != EEXIST) return false;
    }
    return false;
}

static bool back_up_saves(u64 donor) {
    char top[128];
    snprintf(top, sizeof top, SAVES_ROOT "/.donor-saves/%016llx", (unsigned long long)folder_of(donor));
    char old[128];
    snprintf(old, sizeof old, OLD_ROOT "/.donor-saves/%016llx", (unsigned long long)folder_of(donor));
    char original[160];
    snprintf(original, sizeof original, "%s/original-v1", top);
    const int published = save_directory(original);
    if (published < 0) {
        say("the donor's original backup has an unexpected entry at %s; it was left untouched\n", original);
        return false;
    }
    if (published) {
        if (original_backup_valid(original, donor) && R_SUCCEEDED(fsdevCommitDevice("sdmc"))) {
            say("the donor's verified original backup is at %s\n", original);
            return true;
        }
        say("the donor's original backup at %s could not be verified and committed; it was left untouched\n", original);
        return false;
    }
    if ((mkdir(SAVES_ROOT, 0777) && (errno != EEXIST || save_directory(SAVES_ROOT) != 1)) ||
        (mkdir(SAVES_ROOT "/.donor-saves", 0777) &&
         (errno != EEXIST || save_directory(SAVES_ROOT "/.donor-saves") != 1)) ||
        (mkdir(top, 0777) && (errno != EEXIST || save_directory(top) != 1))) {
        say("the donor's supplementary original backup folder could not be opened\n");
        return false;
    }
    static FsSaveDataInfo users[SAVE_PROFILE_LIMIT];
    const int n = donor_saves(donor, users, SAVE_PROFILE_LIMIT);
    if (n < 0) {
        say("the system's list of saves can't be read: the donor's original backup is NOT complete\n");
        return false;
    }
    char pending[192];
    if (!original_backup_stage(pending, sizeof pending, top)) {
        say("the donor's original backup staging directory could not be reserved\n");
        return false;
    }
    SaveRoster roster = {.magic = "BRSAVE6", .count = (unsigned)n};
    for (int k = 0; k < n; k++) {
        FsFileSystem fs;
        if (!open_verified_account_save(&users[k], false, &fs)) goto failed;
        char to[192];
        if (!user_dir(to, sizeof to, pending, &users[k])) { fsFsClose(&fs); goto failed; }
        SaveContents contents = {0};
        copy_errors = 0;
        copy_dir(&fs, "/", to, 0, &contents);
        save_contents_finish(&contents, roster.digests[k]);
        const bool copied = !copy_errors && !copy_verified_save(NULL, to, roster.digests[k]);
        unsigned char live[SAVE_DIGEST_SIZE];
        const bool unchanged = copied && !native_save_tree_digest(&fs, live) &&
                               !memcmp(live, roster.digests[k], sizeof live);
        fsFsClose(&fs);
        if (!unchanged) goto failed;
        roster.users[k] = (SaveAllocation){users[k].uid, users[k].application_id,
                                           users[k].save_data_id, users[k].save_data_index};
    }
    if (!save_roster_write(pending, &roster) || !original_backup_valid(pending, donor) ||
        R_FAILED(fsdevCommitDevice("sdmc")) || listed_path(original) != 0 ||
        rename(pending, original) || R_FAILED(fsdevCommitDevice("sdmc")) ||
        !original_backup_valid(original, donor)) goto failed;
    say("the donor's original saves copied and verified at %s: %d profile(s)%s\n", original, n,
        exists(old) ? "; earlier backup left untouched" : "");
    return true;
failed:
    say("the donor's supplementary original backup is incomplete. Staging: %s\n", pending);
    return false;
}

// Keep the first failed operation for the launch dialog, including across rollback.
static int stage_error(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vsnprintf(why, sizeof why, format, args);
    va_end(args);
    return -1;
}

static int swap_in(u64 donor, const char *slot, BrLaunchState *state) {
    if (!slot || strlen(slot)>sizeof state->slot-34)
        return stage_error("The user save path is too long. No saves were exchanged.");
    char off[300];
    snprintf(off, sizeof off, "%s/nosaveswap", G->data);
    if (exists(off)) {
        return stage_error("Save swapping is disabled by %s.", off);
    }
    static FsSaveDataInfo users[16];
    const int n = donor_saves(donor, users, 16);
    if (n < 0) {
        return stage_error("Could not read the donor's list of user saves.");
    }
    const int slot_exists = save_directory(slot);
    if (slot_exists < 0) return stage_error("Could not read the save slot: %s", slot);
    if (!slot_exists && mkdir(slot, 0777))
        return stage_error("Could not create the save slot (%s): %s", strerror(errno), slot);
    char cur[256], to[256], from[300];
    mkdir(SAVES_ROOT, 0777);
    mkdir(SAVES_ROOT "/.donor-saves", 0777);
    snprintf(to, sizeof to, SAVES_ROOT "/.donor-saves/%016llx", (unsigned long long)folder_of(donor));
    mkdir(to, 0777);
    snprintf(cur, sizeof cur, SAVES_ROOT "/.donor-saves/%016llx/current", (unsigned long long)folder_of(donor));
    rm_tree(cur);
    if (mkdir(cur, 0777)) {
        return stage_error("Could not create the donor backup folder (%s): %s", strerror(errno), cur);
    }
    unsigned char empty[SAVE_DIGEST_SIZE];
    save_contents_finish(&(SaveContents){0}, empty);
    SaveRoster roster = {.magic = "BRSAVE6", .count = (unsigned)n};
    for (int k = 0; k < n; k++) {
        FsFileSystem fs;
        SaveContents contents = {0};
        if (!user_dir(to, sizeof to, cur, &users[k])) return stage_error("The donor backup path is too long.");
        copy_errors = 0;
        if (!open_verified_account_save(&users[k], false, &fs)) copy_errors++;
        else copy_dir(&fs, "/", to, 0, &contents), fsFsClose(&fs);
        save_contents_finish(&contents, roster.digests[k]);
        if (copy_errors) {
            return stage_error("Could not back up a donor profile (%d errors): %s", copy_errors, to);
        }
        if (copy_verified_save(NULL, to, roster.digests[k])) {
            return stage_error("Could not verify the backed-up donor profile in %s.", to);
        }
        roster.users[k] = (SaveAllocation){users[k].uid, users[k].application_id, users[k].save_data_id, users[k].save_data_index};
        if (!user_dir(from, sizeof from, slot, &users[k])) return stage_error("The user save path is too long.");
        const int source = save_directory(from);
        if (source < 0 || (source && save_tree_digest(NULL, from, roster.prepared[k])))
            return stage_error("Could not verify the profile in the game's save slot: %s", from);
        if (!source) memcpy(roster.prepared[k], empty, sizeof empty);
    }
    if (!save_roster_write(cur, &roster)) {
        return stage_error("Could not write the list of donor profiles in %s.", cur);
    }
    state->save_roster = SAVE_ROSTER_VERIFIED_PREPARATION;
    state->saves = 2;  // Until preparation finishes, restore only the donor's backup.
    state->save_started = 0;
    if (!commit_swap_phase(state)) return stage_error("Could not commit the save recovery journal to microSD.");
    say("saves: %s\n", slot);
    int given = 0;
    for (int k = 0; k < n; k++) {
        FsFileSystem fs;
        if (!user_dir(from, sizeof from, slot, &users[k])) return stage_error("The user save path is too long.");
        const int source = save_directory(from);
        if (source < 0 || (!source && memcmp(roster.prepared[k], empty, sizeof empty)))
            return stage_error("The profile in the game's save slot changed during preparation: %s", from);
        if (!open_verified_account_save(&users[k], true, &fs)) {
            return stage_error("The donor save allocation changed or could not be opened for the profile in %s.", from);
        }
        unsigned char live[SAVE_DIGEST_SIZE];
        if (native_save_tree_digest(&fs, live) || memcmp(live, roster.digests[k], sizeof live)) {
            fsFsClose(&fs);
            return stage_error("The donor profile changed or could not be checked during preparation: %s", from);
        }
        state->save_started = (unsigned)k + 1;
        if (!commit_swap_phase(state)) {
            fsFsClose(&fs);
            return stage_error("Could not record which donor profiles preparation reached.");
        }
        copy_errors = 0;
        if (R_FAILED(fsFsCleanDirectoryRecursively(&fs, "/"))) copy_errors++;
        if (!copy_errors && source == 1) copy_errors = copy_verified_save(&fs, from, roster.prepared[k]);
        if (!copy_errors && R_FAILED(fsFsCommit(&fs))) copy_errors++;
        fsFsClose(&fs);
        if (copy_errors) {
            return stage_error("Could not prepare the donor save (%d errors) for the profile in %s.", copy_errors, from);
        }
        given += source == 1;
    }
    say("saves: %d user(s) of the donor's; their saves copied to %s, and %d given the game's from the card (the rest start anew)\n", n, cur, given);
    return 1;
}

typedef struct {
    BrLaunchState *state;
    const char *destination;
} ModCopy;

static bool copy_modset(void *context, const char *root, bool flat) {
    ModCopy *copy = context;
    if (!copy->state->mods[0]) {
        // Recovery owns only this staged merged tree; all source mod folders remain on the card.
        snprintf(copy->state->mods, sizeof copy->state->mods, "%s", G->data);
        if (state_write(copy->state) || mkdir(copy->destination, 0777)) return false;
    }
    mods_files = mods_errors = 0;
    say("Applying RomFS mods: %s\n", root);
    copy_tree(root, copy->destination, flat, 0, false);
    say("RomFS mods: %s (%d files, %d errors)\n", root, mods_files, mods_errors);
    return mods_errors == 0;
}

// ---------------------------------------------------------------- the game moved into the donor's place
static int move_in(u64 folder_id, u64 donor, BrLaunchState *s, bool use_defaults) {
    // A restart must resolve exactly the paths that were moved, including suffixes.
    if (!G->home || !*G->home || strlen(G->home)>=sizeof s->home || strpbrk(G->home,"\t\r\n") ||
        !G->data || !*G->data || strlen(G->data)+sizeof "/exefs_patches">sizeof s->patches ||
        strpbrk(G->data,"\t\r\n") || !G->saves || strlen(G->saves)>=sizeof s->slot ||
        strpbrk(G->saves,"\t\r\n"))
        return stage_error("A path is invalid or too long for recovery. No files were moved.");
    char at[256], from[300], to[300];
    snprintf(at, sizeof at, CONTENTS "/%016llx", (unsigned long long)folder_of(folder_id));
    snprintf(from, sizeof from, "%s/exefs/main", G->home), snprintf(to, sizeof to, "%s/exefs.nsp", G->home);
    const int code = exists(from) || exists(to);
    snprintf(from, sizeof from, "%s/romfs.bin", G->home), snprintf(to, sizeof to, "%s/romfs", G->home);
    const int image = exists(G->romfs_source ? G->romfs_source : from), loose = is_dir(to);
    if (G->external && (!G->confirmed_paths || G->romfs_source || image || loose ||
        !iz_external_cache_path(G->home, G->title)))
        return stage_error("External streaming requires the verified game cache and a confirmed active host.");
    if (!code) return stage_error("Missing or unreadable game code (exefs/main or exefs.nsp) in %s.", G->home);
    if (!image && !loose && !G->romfs_source && !G->external)
        return stage_error("Missing or unreadable game data (romfs.bin or romfs/) in %s.", G->home);
    mkdir("sdmc:/kaihen", 0777);
    mkdir(CONTENTS, 0777);
    memset(s, 0, sizeof *s);
    s->report_game = G->title;
    s->external_title = G->external ? G->title : 0;
    s->report_attempt = G->attempt;
    s->report_nonce = G->recovery_nonce;
    s->report_donor = donor;
    s->report_program = folder_id;
    s->sdsaves = card_saves_for(donor);
    s->stock_standin = s->sdsaves;
    if (s->sdsaves) {
        s->donor = donor;
        s->save_audit_attempt = G->attempt;
    }
    snprintf(s->home, sizeof s->home, "%s", G->home);
    if (G->romfs_source) {
        if (!image || !switch_romfs_source(G->romfs_source))
            return stage_error("Missing or invalid imported RomFS image: %s", G->romfs_source);
        strcpy(s->romfs_source, G->romfs_source);
    }
    snprintf(s->slot, sizeof s->slot, "%s", G->saves);
    s->folder = folder_of(folder_id);
    s->romfs_dir = loose;
    IzRomfsPaths plan;
    if (G->confirmed_paths) {
        if (!iz_path_observe(G->paths_grant).confirmed_paths)
            return stage_error(IZ_PATH_CONFIRMATION_LOST);
        iz_paths_init(&plan, G->attempt);
        const bool use_prepared = image && iz_prepared_romfs_plan(&plan,G->attempt,G->confirmed_paths,G->whole,
            G->skip_user_mods,G->home,G->romfs_source,G->data);
        if (G->external) {
            const int error = iz_external_image_plan(&plan, G->paths_grant, G->external, G->external_endpoint);
            if (error) return stage_error("Cannot use the selected external RomFS: %s. Check the source and active host.", strerror(error));
        }
        if (use_prepared) say("Using verified prepared RomFS image.\n");
        if (image && !use_prepared) {
            char local[320], layer[320];
            snprintf(local, sizeof local, "%s/romfs.bin", G->home);
            snprintf(layer, sizeof layer, "%s/romfs.layer.bin", G->home);
            const int layer_present = listed_in(G->home, "romfs.layer.bin");
            if (layer_present < 0) return stage_error("Could not check for the RomFS update in %s.", G->home);
            iz_paths_image(&plan, G->romfs_source ? G->romfs_source : local, layer_present ? layer : NULL, G->whole);
        }
        if (loose && !use_prepared) {
            snprintf(to, sizeof to, "%s/romfs", G->home);
            iz_paths_directory(&plan, to, false);
        }
        if (!use_prepared && !G->skip_user_mods && iz_modsets_visit(G->data, G->mods, iz_paths_directory, &plan, why, sizeof why) < 0) {
            say("%s\n", why);
            return -1;
        }
        if (plan.fallback && G->external)
            return stage_error("Cannot apply this game's selected external RomFS and mods: %s.", plan.fallback);
        if (plan.fallback) say("Using staged RomFS: %s\n", plan.fallback);
        else {
            s->ini_fingerprint = iz_paths_fingerprint(plan.text, plan.size);
            if (!iz_paths_temp_available(s->ini_fingerprint)) {
                return stage_error("The temporary RomFS configuration from an earlier launch is still present or unreadable.");
            }
        }
    }
    if (!s->ini_fingerprint && G->standard_whole && G->whole && image && !G->skip_user_mods &&
        iz_prepared_stock_lookup(G->home,G->romfs_source,G->data,s->slot,&s->prepared_previous,s->prepared_sha)) {
        if (!iz_prepared_stock_space(G->data))
            return stage_error("Not enough free microSD space for the prepared-image journal and directory.");
    }
    if (!G->skip_user_mods && loose && !s->ini_fingerprint && !s->prepared_sha[0] && G->data && *G->data) {
        const int enabled = iz_modsets_enabled(G->data);
        if (enabled < 0) {
            snprintf(why, sizeof why, "Could not read the game's mod selection or Atmosphere source.");
        } else if (enabled > 0) {
            if (G->confirmed_paths && plan.fallback)
                snprintf(why, sizeof why, "Can't apply selected mods to this romfs/ folder: %s. Change the mod sets or use a full RomFS image.", plan.fallback);
            else
                snprintf(why, sizeof why, "Selected mods for a romfs/ folder need external RomFS paths in a supported session. Disable the mod sets and Atmosphere source to play without them.");
        }
        if (enabled != 0) {
            say("%s\n", why);
            return -1;
        }
    }
    s->romfs_replace = G->whole && image && !s->ini_fingerprint;
    const int present = listed_path(at);
    snprintf(to, sizeof to, "%s.kept", at);
    const int backup = listed_path(to);
    if (present < 0) return stage_error("Could not inspect the donor folder: %s", at);
    if (backup < 0) return stage_error("Could not inspect the donor backup: %s", to);
    if (backup) return stage_error("An earlier donor backup is still present: %s", to);
    if (present) {
        const int guest = iz_return_detect(s->folder);
        if (guest < 0) return stage_error("Could not check the files in the donor folder: %s", at);
        if (guest > 0) return stage_error("Another game appeared in the donor folder. Retry to open file recovery.");
    }
    s->kept = present;
    if (state_write(s)) {
        return stage_error("Could not write the donor's content recovery journal.");
    }
    br_lfs_record_recovery(s, IZ_RECOVERY_STAGED, NULL);
    if (s->kept && rename(at, to)) {
        stage_error("Could not set aside the donor folder (%s): %s", strerror(errno), at);
        br_lfs_put_back(true);
        return -1;
    }
    if (mkdir(at, 0777)) {
        stage_error("Could not create the launch folder (%s): %s", strerror(errno), at);
        br_lfs_put_back(true);
        return -1;
    }
    if (s->ini_fingerprint) {
        if (!iz_path_observe(G->paths_grant).confirmed_paths) {
            stage_error(IZ_PATH_CONFIRMATION_LOST);
            br_lfs_put_back(true);
            return -1;
        }
        if (!iz_paths_install(&plan, at, s->ini_fingerprint)) {
            stage_error("Could not publish the RomFS configuration in %s.", at);
            br_lfs_put_back(true);
            return -1;
        }
        say("nx2.ini: using %s for RomFS and %u loose folders\n",
            G->external ? (G->external_endpoint ? "the selected PC" : "the selected USB drive") : "the SD card", plan.dirs);
    } else if (s->prepared_sha[0]) {
        if (!iz_prepared_stock_move(s->slot,s->prepared_previous,s->prepared_sha,at,false)) {
            stage_error("Could not stage the verified full image in %s.",at);
            br_lfs_put_back(true);
            return -1;
        }
        say("Using verified prepared RomFS with the standard whole-image marker.\n");
    } else {
        // the whole-RomFS mark (an empty romfs.whole beside romfs.bin): made or deleted in the game's folder as the game's option
        // says, then moved in with the rest. A kaiHEN fork serves romfs.bin with it as the game's whole RomFS, in place of the
        // title's, instead of laying its files over the title's one by one (which a game of many files doesn't fit); stock kaiHEN
        // ignores it. It needs a romfs.bin: a game whose files are a romfs/ folder doesn't get it.
        snprintf(from, sizeof from, "%s/romfs.whole", G->home);
        if (G->whole && image) {
            FILE *mark = exists(from) ? NULL : fopen(from, "w");
            if (mark) fclose(mark);
            say(exists(from) ? "romfs.whole: romfs.bin is to be served as the whole RomFS (a kaiHEN fork; stock kaiHEN ignores it)\n"
                             : "romfs.whole couldn't be made: romfs.bin is laid over the title's files\n");
        } else {
            if (G->whole) say("romfs.whole not made: the game's files are a romfs/ folder, not a romfs.bin\n");
            if (exists(from) && remove(from)) say("romfs.whole couldn't be deleted from %s\n", G->home);
        }
    }
    static const char *const parts[] = {"exefs", "exefs.nsp", "romfs.bin", "romfs", "romfs.whole", "romfs.layer.bin"};
    say(s->ini_fingerprint ? "Moving game executables into the donor folder\n" : "Moving game executables and RomFS into the donor folder\n");
    const int move_count = s->ini_fingerprint || s->prepared_sha[0] ? 2 : 6;
    for (int k = 0; k < move_count; k++) {
        char source[544];
        snprintf(source, sizeof source, "%s/%s", G->home, parts[k]);
        const char *part = G->romfs_source && !strcmp(parts[k], "romfs.bin") ? G->romfs_source : source;
        if (!exists(part) && part == source) continue;
        snprintf(to, sizeof to, "%s/%s", at, parts[k]);
        if (rename(part, to)) {
            stage_error("Could not move %s (%s) to %s.", parts[k], strerror(errno), at);
            br_lfs_put_back(true);
            return -1;
        }
        if (lfs_copied) lfs_copied(lfs_progress_context, part);
    }
    if (G->romfs_source && !s->ini_fingerprint && !s->prepared_sha[0]) say("RomFS moved from its Switch import: %s\n", G->romfs_source);
    // The donor's original folder is already set aside. Create the standard
    // marker in our staged folder only; legacy journals do not own this file.
    if (s->romfs_replace) {
        snprintf(to, sizeof to, "%s/romfs.replace", at);
        const int fd = open(to, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd < 0 || close(fd)) {
            stage_error("Could not create the whole-RomFS marker (%s): %s", strerror(errno), to);
            br_lfs_put_back(true);
            return -1;
        }
        say("romfs.replace: using the full game image on supported LayeredFS sessions\n");
    }
    // (nx2-layered's: with Whole RomFS, the game's own system resource size for main.npdm, which the modified kaiHEN serves with
    // it (the title's otherwise): an empty main.npdm.srs.<8 hex> in the exefs folder, any earlier one taken out first. Put back
    // removes it (stand_in_out))
    char ex[300];
    snprintf(ex, sizeof ex, "%s/exefs", at);
    if (G->whole && game_srs_known && !use_defaults && is_dir(ex)) {
        DIR *d = opendir(ex);
        if (d) {
            struct dirent *e;
            char name[400];
            while ((e = readdir(d)))
                if (!strncmp(e->d_name, "main.npdm.srs.", 14) && strlen(e->d_name)==22 &&
                    strspn(e->d_name+14,"0123456789abcdefABCDEF")==8) {
                    int length=snprintf(name,sizeof name,"%s/%s",ex,e->d_name);
                    if (length>0 && (size_t)length<sizeof name) remove(name);
                }
            closedir(d);
        }
        char name[400];
        snprintf(name, sizeof name, "%s/main.npdm.srs.%08x", ex, (unsigned)game_srs);
        FILE *mark = fopen(name, "w");
        if (mark && !fclose(mark)) say("main.npdm's system resource size: the game's own, %u KB (served by the modified kaiHEN)\n", (unsigned)(game_srs >> 10));
        else say("main.npdm's system resource size couldn't be set: the title's own is used\n");
    }
    // (nx2-layered's name filter stand-in: when the game's folder has ngc-sdk.nso (nx2-layered's install makes it: the game's sdk
    // with its ProfanityFilter answering without the ngc:u service) and the game's options allow it, it goes in as the game's sdk,
    // the game's own set aside as sdk.nx2; only renames. Put back moves them back (stand_in_out))
    char ngc_sdk[300], sdk[400], aside[400];
    snprintf(ngc_sdk, sizeof ngc_sdk, "%s/ngc-sdk.nso", G->home);
    snprintf(sdk, sizeof sdk, "%s/sdk", ex), snprintf(aside, sizeof aside, "%s/sdk.nx2", ex);
    if (G->ngc && exists(ngc_sdk) && exists(sdk) && !exists(aside)) {
        if (rename(sdk, aside)) say("the name filter couldn't be put in (the game's sdk wasn't set aside): the console's is used\n");
        else if (rename(ngc_sdk, sdk)) {
            rename(aside, sdk);
            say("the name filter couldn't be put in: the console's is used\n");
        } else say("the name filter: the game's sdk with a filter that needs no service (ngc-sdk.nso)\n");
    }
    if (!s->ini_fingerprint && !s->prepared_sha[0] && !loose) {
        snprintf(to, sizeof to, "%s/romfs", at);
        ModCopy copy = {s, to};
        if (!G->skip_user_mods && iz_modsets_visit(G->data, G->mods, copy_modset, &copy, why, sizeof why) < 0) {
            say("%s\n", why);
            br_lfs_put_back(true);
            return -1;
        }
    } else if (!s->ini_fingerprint && !s->prepared_sha[0]) {
        say("RomFS mod sets apply only to a full image; leaving the game's loose files intact\n");
    }
    // the patches of the game's modules, copied where kaiHEN reads them (deleted when everything is put back)
    snprintf(from, sizeof from, "%s/exefs_patches", G->data);
    if (!G->skip_user_mods && is_dir(from) && !exists(PATCHES)) {
        mkdir("sdmc:/kaihen/exefs_patches", 0777);
        if (strlen(from)>=sizeof s->patches) return stage_error("The patch folder path is too long for recovery.");
        strcpy(s->patches, from);
        mods_errors = mods_files = 0;
        if (state_write(s) || mkdir(PATCHES, 0777)) {
            say("the patches (%s) couldn't be copied in: the game starts without them\n", from);
            s->patches[0] = 0;
            state_write(s);
        } else {
            if (iz_patch_prepare_selection(G->data, at)) copy_tree(from, PATCHES, false, 0, true);
            else say("Skipped optional game-local patches: the selection could not be read.\n");
            say("the patches: %d files copied to " PATCHES "%s\n", mods_files, mods_errors ? " WITH ERRORS" : "");
            if (mods_errors) {
                if (br_lfs_put_back(true) < 0)
                    return stage_error("Could not finish copying game patches. Reopen BreRun to finish recovery.");
                return stage_error("Could not finish copying game patches. Check the SD card and its free space before retrying.");
            }
        }
    }
    say("the game's code and files are in %s\n", at);
    return 0;
}

static bool stage_native_resources(BrLaunchState *s, const uint8_t *memory, size_t size) {
    char stage[256];
    snprintf(stage, sizeof stage, CONTENTS "/%016llx", (unsigned long long)s->folder);
    // The guest file may only leave ExeFS after recovery has a durable record.
    return iz_native_resource_plan(stage, memory, size, &s->native_edit) &&
           (!s->native_edit.mode || !state_write(s)) &&
           iz_native_resource_apply(stage, memory, size, &s->native_edit);
}

// ---------------------------------------------------------------- a title's save made larger (nx2-layered's enlarge_saves)
// The title's save of each user is copied to a new, verified directory under
// .donor-saves/<title>/before-enlarge/ before fsp-srv enlarges it. Older copies
// are kept. A failed or interrupted copy never authorizes an extension.
static bool reserve_enlarge_backup(const char *top, const FsSaveDataInfo *user,
                                   char stage[256], char published[256]) {
    const u64 seed = armGetSystemTick() ^ ((u64)time(NULL) << 16) ^ (u64)getpid();
    for (unsigned i = 0; i < 128; ++i) {
        char leaf[64];
        const int n = snprintf(leaf, sizeof leaf, "%016llx%016llx-%08llx",
                               (unsigned long long)user->uid.uid[1],
                               (unsigned long long)user->uid.uid[0],
                               (unsigned long long)((seed + i) & 0xffffffffu));
        const int a = snprintf(stage, 256, "%s/.pending-%s", top, leaf);
        const int b = snprintf(published, 256, "%s/%s", top, leaf);
        if (n < 0 || n >= (int)sizeof leaf || a < 0 || a >= 256 || b < 0 || b >= 256)
            return false;
        const int target = listed_path(published);
        if (target < 0) return false;
        if (target) continue;
        if (!mkdir(stage, 0700)) return true;
        if (errno != EEXIST) return false;
    }
    return false;
}

static bool prepare_enlarge_backup(const FsSaveDataInfo *user, const char *top, char published[256]) {
    char stage[256];
    if (!reserve_enlarge_backup(top, user, stage, published)) {
        say("enlarge: could not reserve an unused backup directory; existing copies were kept\n");
        return false;
    }
    FsFileSystem fs;
    if (!open_verified_account_save(user, false, &fs)) goto failed;
    SaveContents contents = {0};
    copy_errors = 0;
    copy_dir(&fs, "/", stage, 0, &contents);
    unsigned char digest[SAVE_DIGEST_SIZE], live[SAVE_DIGEST_SIZE];
    save_contents_finish(&contents, digest);
    const bool copied = !copy_errors && !copy_verified_save(NULL, stage, digest);
    const bool unchanged = copied && !native_save_tree_digest(&fs, live) &&
                           !memcmp(live, digest, sizeof live);
    fsFsClose(&fs);
    if (!unchanged || R_FAILED(fsdevCommitDevice("sdmc"))) goto failed;

    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd || listed_path(published) != 0 ||
        R_FAILED(fsFsRenameDirectory(sd, stage + 5, published + 5))) goto failed;
    // The published copy remains for inspection if the final commit fails.
    // Neither that failure nor a changed SD tree may resize the native save.
    if (R_FAILED(fsdevCommitDevice("sdmc")) || copy_verified_save(NULL, published, digest)) goto failed;
    return true;
failed:
    say("enlarge: verified backup could not be published at %s; staging, if present, is %s\n", published, stage);
    return false;
}

// Make a donor's data and journal at least as large as the selected game asks.
// The title was found too small during the last launch (lfs_launch's 2).
int lfs_enlarge(const LfsPreview *preview, const char *data, char *msg, size_t size) {
    msg[0] = 0;
    if (preview->sdsaves) {
        snprintf(msg, size, "Save resizing is not used for the selected SD account-save route.");
        return -1;
    }
    if (lfs_in_place()) {
        snprintf(msg, size, "Close the running game and reopen BreRun to restore the donor first.");
        return -1;
    }
    if (!preview->small || !preview->donor || preview->need > INT64_MAX - 0x3fff ||
        preview->need_journal > INT64_MAX - 0x3fff) {
        snprintf(msg, size, "Could not verify the required save allocation.");
        return -1;
    }
    const u64 donor = preview->donor;
    char log_path[300];
    snprintf(log_path, sizeof log_path, "%s/layered-log.txt", data);
    log_file = fopen(log_path, "a");
    static FsSaveDataInfo users[16];
    const int n = donor_saves(donor, users, 16);
    if (n <= 0) {
        snprintf(msg, size, n < 0 ? "The donor's saves could not be listed." :
                 "The donor has no user save yet. Open the donor with the intended profile to create one first.");
        if (log_file) fclose(log_file), log_file = NULL;
        return -1;
    }
    const u64 need = (preview->need + 0x3fff) & ~0x3fffull;
    const u64 jneed = (preview->need_journal + 0x3fff) & ~0x3fffull;
    char top[160];
    const int top_size = snprintf(top, sizeof top, SAVES_ROOT "/.donor-saves/%016llx",
                                  (unsigned long long)folder_of(donor));
    if (top_size < 0 || top_size >= (int)sizeof top ||
        (mkdir(SAVES_ROOT, 0777) && (errno != EEXIST || save_directory(SAVES_ROOT) != 1)) ||
        (mkdir(SAVES_ROOT "/.donor-saves", 0777) &&
         (errno != EEXIST || save_directory(SAVES_ROOT "/.donor-saves") != 1)) ||
        (mkdir(top, 0777) && (errno != EEXIST || save_directory(top) != 1)) ||
        (size_t)top_size + sizeof("/before-enlarge") > sizeof top) {
        snprintf(msg, size, "The donor backup directory could not be opened.");
        if (log_file) fclose(log_file), log_file = NULL;
        return -1;
    }
    strcat(top, "/before-enlarge");
    if (mkdir(top, 0777) && (errno != EEXIST || save_directory(top) != 1)) {
        snprintf(msg, size, "The donor backup directory could not be opened.");
        if (log_file) fclose(log_file), log_file = NULL;
        return -1;
    }
    appletBeginBlockingHomeButton(0);
    say("Checking and enlarging donor saved data for %016llx\n", (unsigned long long)donor);
    int done = 0, bad = 0, already = 0;
    for (int k = 0; k < n; k++) {
        FsSaveDataExtraData x;
        memset(&x, 0, sizeof x);
        if (R_FAILED(fsReadSaveDataFileSystemExtraDataBySaveDataSpaceId(&x, sizeof x, FsSaveDataSpaceId_User, users[k].save_data_id)) || !x.data_size) {
            say("enlarge: a user's save sizes can't be read: left as it is\n"), bad++;
            continue;
        }
        const u64 d = (u64)x.data_size > need ? (u64)x.data_size : need, j = (u64)x.journal_size > jneed ? (u64)x.journal_size : jneed;
        if (d == (u64)x.data_size && j == (u64)x.journal_size) {
            already++;
            continue;
        }
        char copy[256];
        if (!prepare_enlarge_backup(&users[k], top, copy)) {
            say("enlarge: a user's save could not be backed up and verified; it was left as it is\n"), bad++;
            continue;
        }
        say("enlarge: verified backup for this profile: %s\n", copy);
        const Result rc = fsExtendSaveDataFileSystem(FsSaveDataSpaceId_User, users[k].save_data_id, (s64)d, (s64)j);
        FsSaveDataExtraData y;
        memset(&y, 0, sizeof y);
        fsReadSaveDataFileSystemExtraDataBySaveDataSpaceId(&y, sizeof y, FsSaveDataSpaceId_User, users[k].save_data_id);
        say("enlarge %016llx: %lld/%lld KB -> %lld/%lld KB: %x (now %lld/%lld KB)\n", (unsigned long long)donor, (long long)(x.data_size >> 10),
            (long long)(x.journal_size >> 10), (long long)(d >> 10), (long long)(j >> 10), rc, (long long)(y.data_size >> 10),
            (long long)(y.journal_size >> 10));
        if (R_FAILED(rc) || (u64)y.data_size < d || (u64)y.journal_size < j) bad++;
        else done++;
    }
    appletEndBlockingHomeButton();
    fits_forget();
    snprintf(msg, size, "%d user(s)' save enlarged to %llu KB (journal %llu KB)%s%s.%s", done, (unsigned long long)(need >> 10),
             (unsigned long long)(jneed >> 10), already ? ", the others were large enough" : "", bad ? "; SOME COULDN'T BE (the game's layered-log.txt says why)" : "",
             done ? " The copies taken first are in /nx2/.donor-saves/<title>/before-enlarge/." : "");
    if (log_file) fclose(log_file), log_file = NULL;
    return bad ? -1 : 0;
}

// The game's save size (need_save, need_journal): what it gives, else its installed copy's control data, else its saves on the
// card (nx2-layered's: twice what is there, the journal one and a half times), else not known (save_note 2).
static int save_note;
static void need_of(const LfsGame *g) {
    fits_forget();
    if (card_saves_planned()) {
        need_save = need_journal = 0;
        save_note = 0;
        return;
    }
    need_save = g->save, need_journal = g->journal, save_note = 0;
    if (!need_save && !need_journal && has(g->title) && save_sizes(g->title, &need_save, &need_journal))
        say("the game's save, as its installed copy's control data asks: %llu KB, journal %llu KB\n", (unsigned long long)(need_save >> 10),
            (unsigned long long)(need_journal >> 10));
    if (need_save || need_journal) return;
    if (g->card_save) {
        const u64 mb = 1ull << 20, total = g->card_save;
        need_save = ((total * 2 + mb - 1) / mb) * mb;
        need_journal = ((total + total / 2 + mb - 1) / mb) * mb;
        save_note = 1;
        say("the game's save isn't told by any control data; from its saves on the card (%llu KB): taken as %llu KB, journal %llu KB\n",
            (unsigned long long)(total >> 10), (unsigned long long)(need_save >> 10), (unsigned long long)(need_journal >> 10));
    } else {
        save_note = 2;
        say("the game's save isn't told by any control data, and it has no saves on the card: its size isn't known\n");
    }
}
// (a size most games fit in, offered when the game's own isn't known: a part of the title's already larger is kept)
static const u64 kGuess = 32ull << 20, kJGuess = 16ull << 20;
static void check_save_allocation(LfsPreview *preview) {
    if (card_saves_for(preview->donor)) {
        preview->sdsaves = 1;
        return;
    }
    preview->note = save_note;
    preview->need = save_note == 2 ? kGuess : need_save;
    preview->need_journal = save_note == 2 ? kJGuess : need_journal;
    preview->save_known = save_sizes(preview->donor, &preview->save, &preview->journal);
    if (!preview->self && (!preview->save_known || preview->save < preview->need ||
                           preview->journal < preview->need_journal))
        preview->small = save_note == 2 ? 2 : 1;
}
// the saves the game plays with in its own place: the console's own, unless the game's options chose a slot for that
static const char *self_slot(void) { return G->self_saves && G->self_saves[0] ? G->self_saves : NULL; }

// Only use a local, complete control record. Do not fetch assets from an
// external source or guess the game's policy from the installed donor.
static unsigned game_startup_logo(const LfsGame *game) {
    char path[FS_MAX_PATH];
    struct stat st;
    if (game->external || !game->home || !*game->home) return BR_LOGO_UNKNOWN;
    int n = snprintf(path, sizeof path, "%s/control.nacp", game->home);
    if (n < 0 || (size_t)n >= sizeof path || lstat(path, &st) || !S_ISREG(st.st_mode) ||
        st.st_size != sizeof(NacpStruct)) return BR_LOGO_UNKNOWN;
    FILE *f = fopen(path, "rb");
    if (!f) return BR_LOGO_UNKNOWN;
    int byte = fseek(f, offsetof(NacpStruct, logo_handling), SEEK_SET) == 0 ? fgetc(f) : EOF;
    if (ferror(f)) byte = EOF;
    return fclose(f) || byte == EOF ? BR_LOGO_UNKNOWN : br_logo_policy((unsigned)byte);
}

#include "../logo_choice.h"

static int lfs_preview_impl(const LfsGame *g, LfsPreview *o) {
    G = g;
    memset(o, 0, sizeof *o);
    if (!sd_preflight(g, o->save_reason, sizeof o->save_reason, false)) {
        snprintf(o->why, sizeof o->why, "%s", o->save_reason);
        return -1;
    }
    if (R_FAILED(nsInitialize())) {
        snprintf(o->why, sizeof o->why, "The console's list of games can't be read.");
        return -1;
    }
    br_stage("Reading game and donor metadata");
    titles_read();
    need_of(g);
    host = read_host();
    lfs_host = host;
    log_launch_host();
    asked_n = 0;
    lfs_aspace = g->aspace;
    lfs_self = g->require_known_bits ? 0 : g->title;
    game_npdm();
    o->requested_srs = game_srs;
    o->requested_stack = game_stack;
    lfs_srs = (g->whole || g->native_resources) ? 0 : game_srs;  // (Whole RomFS: the modified kaiHEN gives the game its own size)
    lfs_by_hand = !g->require_known_bits && (g->mode == MODE_CURRENT || g->mode == MODE_TITLE);
    // Keep the game policy for the chooser even if the previous donor is gone.
    o->game_logo = game_startup_logo(g);
    u64 donor = pick();
    if (!donor) {
        snprintf(o->why, sizeof o->why, "%s", why);
        o->choose_again = g->mode == MODE_TITLE;
        nsExit();
        return -1;
    }
    name_and_user_of(donor, o->name, sizeof o->name, &o->startup_user);
    donor = preview_logo_choice(g, o, donor);
    o->native_memory_small = donor_fit(donor) == IZ_DONOR_MEMORY_SMALL;
    o->donor = donor;
    o->standin = standin_planned(donor);
    o->sdsaves = card_saves_for(donor);
    if (!o->name[0]) snprintf(o->name, sizeof o->name, "the title %016llx", (unsigned long long)donor);
    o->self = is_self(donor);
    if (!g->sdsaves || o->sdsaves || o->self) o->save_reason[0] = 0;
    o->random = g->mode == MODE_RANDOM;
    const u64 program = switch2_program(g->kind, g->title, donor);
    o->card_out = !donor_available(donor, program);
    o->bits_unknown = g->kind == 4 && !o->self && !is_32bit(donor);
    if (!o->self) {
        const int f = npdm_flags(program);
        o->bits = f < 0 ? 0 : (f & 1) ? 64 : 32;
    }
    game_services_missing(donor, o->services, sizeof o->services);
    if (!o->self || self_slot()) check_save_allocation(o);
    nsExit();
    return 0;
}

int lfs_preview(const LfsGame *g, LfsPreview *o) {
    // Donor checks can stop in the preview before lfs_launch is called. Keep
    // the same attempt's actual Loader/HEN error there, not only the UI text.
    FILE *previous = log_file;
    log_file = NULL;
    char path[400];
    if (g->data && g->data[0] && snprintf(path, sizeof path, "%s/layered-log.txt", g->data) < (int)sizeof path) {
        if (!mkdir(g->data, 0777) || errno == EEXIST) log_file = fopen(path, "a");
    }
#ifdef IZ_NUP_VERSION
    say("\nNX2 BreRun %s | LayeredFS preview\n", IZ_NUP_VERSION);
#endif
    say("\nPreview %016llx | %s (%016llx) | direct SD saves: %s\n",
        (unsigned long long)g->attempt, g->name, (unsigned long long)g->title, g->sdsaves ? "requested" : "off");
    const int result = lfs_preview_impl(g, o);
    if (result < 0) say("Preview result %d: %s\n", result, o->why);
    else say("Preview result 0: donor %016llx; save route %s\n", (unsigned long long)o->donor,
             o->sdsaves ? "direct microSD" : "normal save swap or own installed save");
    if (log_file) fclose(log_file);
    log_file = previous;
    return result;
}

static bool game_content_still_matches(const LfsGame *g, char *msg, size_t size) {
    if (g->external) {
        if (g->title != g->external->title || g->content_bytes != g->external->image_bytes ||
            g->content_parts != g->external->parts || iz_external_cache_verify(g->home, g->title)) {
            snprintf(msg, size, "The cached game files changed. Open the external library and select the game again.");
            return false;
        }
        if (!g->confirmed_paths || iz_external_image_check(g->paths_grant)) {
            snprintf(msg, size, "External streaming needs a supported HEN and RO pair. Check External RomFS paths for the active host.");
            return false;
        }
        return true;
    }
    IzLayeredMetadata current = {0};
    if (iz_layered_romfs_blocked(g->home)) {
        snprintf(msg, size, "The prepared RomFS failed verification. Rebuild it from the original NUP.");
        return false;
    }
    if (!iz_layered_switch_folder(g->home, g->romfs_source, &current) ||
        current.title != g->title || current.bytes != g->content_bytes ||
        current.romfs_parts != g->content_parts) {
        snprintf(msg, size, "The game's prepared files changed since selection. Reopen the game in BreRun and inspect its files.");
        return false;
    }
    if (!iz_layered_inventory_verify(g->home, msg, size)) return false;
    if (!iz_layered_check_romfs(g->home, g->romfs_source, &current)) {
        snprintf(msg, size, "The RomFS image header is damaged or unreadable. Check the game files before launching.");
        return false;
    }
    return true;
}

int lfs_launch(const LfsGame *g, LfsPreview *preview, char *msg, size_t size) {
    G = g;
    char mod_request[IZ_MOD_REPORT_CAP];
    iz_modsets_request_report(g->data, g->skip_user_mods, g->mods && *g->mods, mod_request);
    uint64_t expected_program = 0;
    bool donor_selected = false, reached_launch = false, report_started = false;
    const char *report_step = "Checking previous recovery";
    br_stage(report_step);
    msg[0] = 0;
    recovery_save_warning[0] = 0;
    preview->choose_again = 0;
    preview->donor_memory_error = 0;
    preview->return_donor = 0;
    preview->pinned_launch_nonce = 0;
    preview->standin = preview->sdsaves = 0;
    preview->user_selected = 0;
    char path[FS_MAX_PATH];
    mkdir(g->data, 0777);
    const LfsPreview unresolved = {0};
    const int path_size = snprintf(path, sizeof path, "%s/layered-log.txt", g->data);
    log_file = path_size >= 0 && (size_t)path_size < sizeof path ? fopen(path, "a") : NULL;
#ifdef IZ_NUP_VERSION
    say("\nNX2 BreRun %s | LayeredFS launch\n", IZ_NUP_VERSION);
#endif
    say("\nLaunch %016llx | %s (%016llx), %s, by kaiHEN's LayeredFS (BreRun)\nits files: %s\n",
        (unsigned long long)g->attempt, g->name, (unsigned long long)g->title, kind_name(g->kind), g->home);
    int result = -1;
    if (iz_return_pending() || iz_split_pending()) {
        snprintf(msg, size, "Game file recovery is pending. Reopen BreRun to resume it.");
        goto end;
    }
    BrRecoverySelection selection = {.records = launch_recorded()};
    if (check_recovery_journals(msg, size, &selection) < 0) {
        say("%s\n", msg);
        goto end;
    }
    if (launch_recorded() != selection.records || iz_return_pending() || iz_split_pending()) {
        snprintf(msg, size, "The recovery records changed. Keep the donor closed and retry.");
        goto end;
    }
    if (selection.records) {
        say("putting back what an earlier start moved\n");
        if (br_lfs_recover(false, NULL, &selection) < 0 || put_back() < 0) {
            snprintf(msg, size, "What an earlier start moved couldn't all be put back, so nothing more is done. The game's "
                     "layered-log.txt says what is left.");
            goto end;
        }
        if (recovery_save_warning[0]) {
            snprintf(msg, size, "%s", recovery_save_warning);
            goto end;
        }
    }
    if (!iz_layered_language_restore(msg, size)) goto end;
    // Until the previous donor is safe, its report still belongs to the open
    // session, even when the new request selects the same game.
    report_started = true;
    iz_write_launch_observation(g, &unresolved, 0, NULL, NULL,
                                "Preparation started. No launch request has been recorded.", mod_request, false);
    report_step = "Checking the prepared game files";
    br_stage(report_step);
    preview->content_changed = !game_content_still_matches(g, msg, size);
    if (preview->content_changed) goto end;
    if (g->kind == 4 && g->overlay32 && !arm32_overlay(g->home, false, msg, size)) goto end;
    report_step = "Checking the SD save module";
    br_stage(report_step);
    if (!sd_preflight(g, preview->save_reason, sizeof preview->save_reason, true)) {
        snprintf(msg, size, "%s", preview->save_reason);
        goto end;
    }
    report_step = "Selecting a compatible installed donor";
    br_stage(report_step);
    if (R_FAILED(nsInitialize())) {
        snprintf(msg, size, "The console's list of games can't be read: nothing was done.");
        goto end;
    }
    br_stage("Reading game and donor metadata");
    titles_read();
    need_of(g);
    host = read_host();
    lfs_host = host;
    lfs_aspace = g->aspace;
    lfs_self = g->require_known_bits ? 0 : g->title;
    game_npdm();
    lfs_srs = (g->whole || g->native_resources) ? 0 : game_srs;
    lfs_by_hand = !g->require_known_bits && (g->mode == MODE_CURRENT || g->mode == MODE_TITLE);  // (kind 4: a title of unknown kind only when chosen so)
    asked_n = 0;
    say("titles on the console (with any game card it knows): %d\n", lfs_n);
    log_launch_host();
    const u64 donor = pick();
    if (!donor) {
        preview->choose_again = g->mode == MODE_TITLE;
        say("no donor: %s\n", why);
        snprintf(msg, size, "%s", why);
        nsExit();
        goto end;
    }
    preview->standin = standin_planned(donor);
    preview->sdsaves = card_saves_for(donor);
    say("save route: %s; stand-in %s\n", preview->sdsaves ? "account saves on microSD" :
        is_self(donor) && !self_slot() ? "own installed save" : "save swap and restore",
        preview->standin ? "on" : "off or inapplicable");
    char dname[256] = {0};
    name_and_user_of(donor, dname, sizeof dname, &preview->startup_user);
    preview->game_logo = game_startup_logo(g);
    say("Startup logo: game %s, donor %s. %s\n", br_logo_name(preview->game_logo),
        br_logo_name(preview->startup_user.logo),
        br_logo_risk(preview->game_logo, preview->startup_user.logo) ? BR_LOGO_TIP : "");
    if (g->kind == 2 || g->kind == 3) {
        const LfsStartupUser user = preview->startup_user;
        if (user.read)
            say("Donor startup user: %s (mode %u, options 0x%02x, switch lock %u).\n",
                lfs_startup_user_label(user), user.mode, user.options, user.switch_lock);
        else say("Donor startup user: control data unavailable.\n");
        if (g->require_user) say("Switch 2: select a user at handoff independently of the donor and slot.\n");
        else say("Horizon handles profile selection. The save slot does not select a system user.\n");
    }
    if (donor && donor_fit(donor) == IZ_DONOR_MEMORY_SMALL)
        say("the donor's native resources are below the game's request (stack %u KiB, system reserve %u KiB)\n",
            (unsigned)(game_stack >> 10), (unsigned)(game_srs >> 10));
    if (g->language)
        say("game language: requested %.8s\n", (const char *)&g->language);
    if (!dname[0]) snprintf(dname, sizeof dname, "the title %016llx", (unsigned long long)donor);
    preview->donor = donor;
    preview->self = is_self(donor);
    if (g->mode == MODE_TITLE && g->chosen == donor) preview->pinned_launch_nonce = g->recovery_nonce;
    donor_selected = true;
    const u64 program = switch2_program(g->kind, g->title, donor);
    expected_program = run_id(program);
    report_step = "Checking the donor and selected save route";
    br_stage(report_step);
    if (lfs_needs_save_choice(g->sdsaves, preview, g->fallback_donor)) {
        snprintf(preview->name, sizeof preview->name, "%s", dname);
        if (!preview->save_reason[0])
            snprintf(preview->save_reason, sizeof preview->save_reason, "Direct microSD account saves are unavailable for this launch.");
        snprintf(msg, size, "%s", preview->save_reason);
        nsExit();
        result = 6;
        goto end;
    }
    // A donor whose process type could not be read needs explicit confirmation.
    if (g->kind == 4 && !is_self(donor) && !is_32bit(donor) && !g->bits_ok) {
        say("the donor's kind can't be read: it may be 64-bit\n");
        snprintf(msg, size, "Careful: whether %s is a 32-bit game can't be read on this console. This game is 32-bit, and runs only in "
                 "place of a 32-bit title: in place of a 64-bit one it won't start (the console closes it with an error; nothing is "
                 "damaged, and opening BreRun again puts everything back).", dname);
        nsExit();
        result = 3;
        goto end;
    }
    // (nx2-layered's: the services the game uses that the title doesn't allow: it runs with that title's permissions, and may close
    // with an error when it uses one. Said once; with `svc_ok` it starts all the same)
    char missing_svc[400];
    if (!g->svc_ok && game_services_missing(donor, missing_svc, sizeof missing_svc)) {
        say("services the game uses that %016llx doesn't allow: %s\n", (unsigned long long)donor, missing_svc);
        snprintf(msg, size, "%s doesn't allow services this game uses: %s. The game runs with that title's permissions, so it is refused "
                 "them, and it may close with an error when it uses one (ngc:u, for one, is the check of a name as it is entered).",
                 dname, missing_svc);
        nsExit();
        result = 4;
        goto end;
    }
    if (!card_saves_for(donor) && !is_self(donor)) {
        LfsPreview allocation = {.donor = donor, .standin = standin_planned(donor), .startup_user = preview->startup_user, .game_logo = preview->game_logo};
        check_save_allocation(&allocation);
        say("save allocation (KiB): donor %llu data/%llu journal; target %llu data/%llu journal%s%s\n",
            (unsigned long long)(allocation.save >> 10), (unsigned long long)(allocation.journal >> 10),
            (unsigned long long)(allocation.need >> 10), (unsigned long long)(allocation.need_journal >> 10),
            allocation.note == 2 ? " (fallback)" : "", allocation.save_known ? "" : " (donor allocation unreadable)");
        if (allocation.small) {
            snprintf(allocation.name, sizeof allocation.name, "%s", dname);
            *preview = allocation;
            nsExit();
            result = 2;
            goto end;
        }
    }
    const u64 run = expected_program;
    // Inspect before the .kept check and before any new launch can touch a save.
    if (iz_return_detect(folder_of(run)) == 1) {
        preview->return_donor = folder_of(run);
        nsExit();
        result = 5;
        snprintf(msg, size, "An earlier game's files are still in the selected donor.");
        goto end;
    }
    const int card_out = !donor_available(donor, program);
    if (card_out && lfs_native_switch2(g->title, g->kind)) {
        nsExit();
        snprintf(msg, size, "The selected donor is no longer available. Insert its card or choose another donor.");
        goto end;
    }
    if (!launch_host_ready(g)) {
        nsExit();
        snprintf(msg, size, "The active kaiHEN host changed or LayeredFS is unavailable. Reopen BreRun and try again.");
        goto end;
    }
    report_step = "Checking the donor's memory settings";
    br_stage(report_step);
    const char *native_error = NULL;
    const bool check_memory = g->gpu_mib ||
        (g->native_resources && (game_gpu || is_self(donor) || donor_fit(donor) != IZ_DONOR_MEMORY_FITS));
    if (check_memory && g->native_resources)
        say("Native memory request: stack %u KiB, system reserve %u KiB, graphics %u MiB, override %u MiB\n",
            (unsigned)(game_stack >> 10), (unsigned)(game_srs >> 10), (unsigned)(game_gpu >> 20), (unsigned)g->gpu_mib);
    bool use_defaults = false;
    const size_t native_bytes = check_memory ? prepare_native_resources(g, run, donor, card_out, &native_error, &use_defaults) : 0;
    if (native_error) {
        preview->donor_memory_error = 1;
        nsExit();
        snprintf(msg, size, "%s", native_error);
        say("%s\n", msg);
        goto end;
    }
    if (g->native_resources && !g->whole && !is_self(donor) && !native_bytes && game_srs) {
        const long long current = title_srs(run);
        if (current >= 0 && (uint64_t)current < game_srs) {
            preview->donor_memory_error = 1;
            nsExit();
            snprintf(msg, size, "The donor's native memory reserve is too small. Insert its card or select a donor with a larger reserve.");
            say("%s\n", msg);
            goto end;
        }
    }
    nsExit();
    say("the donor: %016llx, %s (runs as %016llx)%s%s\n", (unsigned long long)donor, dname, (unsigned long long)run,
        is_self(donor) ? " (the game itself)" : "", card_out ? "; its game card isn't in" : "");
    // the slot the game plays with, swapped into the title's saves. In its own place the console's saves are its own, used as they
    // are unless its options chose a slot for that (nx2-layered's selfsave): then swapped as any title's, its own copied aside first
    report_step = "Verifying the selected save slot and donor backup";
    br_stage(report_step);
    const char *slot = card_saves_for(donor) ? NULL : is_self(donor) ? self_slot() : g->saves;
    if (slot && strlen(slot)>sizeof ((BrLaunchState*)0)->slot-34) {
        snprintf(msg,size,"The user save path is too long. No files were moved.");
        goto end;
    }
    // This historical, one-time copy is supplementary. swap_in below makes and
    // verifies a separate current/ backup before touching the donor save.
    if (slot && !back_up_saves(donor))
        say("the supplementary original backup is unavailable; the verified current/ exchange backup is still required\n");
    if (card_saves_for(donor)) {
        if (!sd_prepare_slot(g, msg, size)) goto end;
        char snapshot[512], attempt[32];
        bool reused = false;
        snprintf(attempt, sizeof attempt, "%016llx", (unsigned long long)g->attempt);
        say("Verifying a pre-launch copy of the selected microSD save slot\n");
        const IzSaveBackupResult saved = iz_prepare_prelaunch_snapshot(g->saves, attempt, snapshot, sizeof snapshot, &reused);
        if (saved != IZ_SAVE_BACKUP_DONE && saved != IZ_SAVE_BACKUP_EMPTY) {
            if (saved == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED) {
                say("pre-launch snapshot visible but not confirmed: %s\n", snapshot);
                snprintf(msg, size, "The card did not confirm the pre-launch snapshot. Retry, or confirm it in save history.");
            } else {
                snprintf(msg, size, "The microSD save slot could not be backed up and verified. Check free space and card access. The game was not started.");
            }
            goto end;
        }
        if (reused) say("reused verified pre-launch save snapshot: %s\n", snapshot);
        else if (saved == IZ_SAVE_BACKUP_DONE) say("pre-launch save snapshot: %s\n", snapshot);
        else if (sd_device_game(g)) say("pre-launch save snapshot: no account or shared data in this slot\n");
        else say("pre-launch save snapshot: the account save slot is empty\n");
        say("Reading the donor's original save fingerprints; system saves are opened read-only\n");
        if (!iz_donor_save_audit_before(g->saves, donor, g->attempt, msg, size)) goto end;
        say("donor save audit baseline: %s/.brerun-donor-%016llx-before.tsv\n", g->saves, (unsigned long long)g->attempt);
    }
    BrLaunchState s;
    why[0] = 0;
    report_step = "Preparing game files and selected resources";
    br_stage(report_step);
    if (!launch_host_ready(g)) {
        snprintf(msg, size, "LayeredFS became unavailable before staging. Reopen BreRun and try again.");
        goto end;
    }
    br_stage("Moving game files on microSD");
    if (move_in(run, donor, &s, use_defaults) < 0) {
        snprintf(msg, size, "%s", why);
        goto end;
    }
    if (native_bytes || use_defaults) {
        const u8 *memory = use_defaults ? NULL : native_memory_file;
        if (!stage_native_resources(&s, memory, native_bytes)) {
            br_lfs_put_back(true);
            snprintf(msg, size, "Could not stage the native memory settings. Check the LayeredFS log before retrying.");
            goto end;
        }
        if (use_defaults) say("No main.npdm override staged. The system will use the donor's own settings.\n");
        else say("native memory settings offered for %016llx: stack %u KiB, system reserve %u KiB, graphics %u MiB\n",
            (unsigned long long)run, (unsigned)(donor_word(native_memory_file + 0x1c) >> 10),
            (unsigned)(donor_word(native_memory_file + 0x14) >> 10), (unsigned)(donor_word(native_memory_file + 0x10) >> 20));
    }
    if (g->language) {
        report_step = "Applying the selected game language";
        br_stage(report_step);
        char exefs[320];
        snprintf(exefs, sizeof exefs, CONTENTS "/%016llx/exefs", (unsigned long long)s.folder);
        if (iz_layered_language_stage_clear(exefs)) {
            s.locale_sdk = 1;
            if (state_write(&s)) {
                br_lfs_put_back(true);
                snprintf(msg, size, "Could not save the game language recovery journal.");
                goto end;
            }
            bool saved_language;
            const char *error = iz_layered_stage_game_language(exefs, g->title, g->language, g->require_language, &saved_language);
            if (error) {
                if (g->require_language) {
                    say("game language failed: %s\n", error);
                    if (br_lfs_put_back(true) < 0)
                        snprintf(msg, size, "Language preparation failed. Reopen BreRun to finish recovery.");
                    else
                        snprintf(msg, size, "Cannot apply %.8s. %s Check the game files and free space, or choose System in Game language.",
                                 (const char *)&g->language, error);
                    goto end;
                }
                say("game language skipped: %s\n", error);
                if (!iz_layered_restore_game_sdk(exefs)) {
                    if (br_lfs_put_back(true) < 0)
                        snprintf(msg, size, "Could not restore the game modules. Reopen BreRun to finish recovery.");
                    else snprintf(msg, size, "The language override failed and the original game files were restored.");
                    goto end;
                }
                s.locale_sdk = 0;
            } else {
                say("game language: staged SDK%s for %.8s\n", saved_language ? " and saved-language readers" : "",
                    (const char *)&g->language);
            }
        } else if (g->require_language) {
            say("game language failed: existing language files in ExeFS\n");
            const int restored = br_lfs_put_back(true);
            snprintf(msg, size, "%s", restored < 0 ? "Reopen BreRun to finish language recovery." :
                     "A previous language file is still present in ExeFS. Check the game folder before retrying.");
            goto end;
        } else {
            say("game language skipped: a previous override is still present in the prepared files\n");
        }
    }
    if (standin_planned(donor)) {
        char stage[256];
        snprintf(stage, sizeof stage, CONTENTS "/%016llx", (unsigned long long)s.folder);
        if (!sd_inject(stage, donor, s.sdsaves ? g->saves : NULL, msg, size)) {
            br_lfs_put_back(true);
            const size_t used = strlen(msg);
            snprintf(msg + used, size - used, "\nTo retry without the module, set Service stand-in to Off. This disables direct SD saves.");
            goto end;
        }
    }
    if (g->kind == 4 && g->overlay32) {
        char stage[256];
        snprintf(stage, sizeof stage, CONTENTS "/%016llx", (unsigned long long)s.folder);
        if (!arm32_overlay(stage, true, msg, size)) {
            br_lfs_put_back(true);
            goto end;
        }
    }
    report_step = "Committing the selected save route";
    br_stage(report_step);
    if (s.sdsaves) {
        // Recovery restores executable files and audits donor saves; it never swaps them.
        if (state_write(&s)) {
            br_lfs_put_back(true);
            snprintf(msg, size, "Could not commit the direct-save launch journal. The game was not started.");
            goto end;
        }
    } else if (slot) {
        say("Backing up donor saves and preparing the game's save slot\n");
        s.donor = folder_of(donor);
        snprintf(s.slot, sizeof s.slot, "%s", slot);
        br_stage("Copying and verifying saves");
        if (swap_in(donor, slot, &s) < 0) {
            br_lfs_put_back(true);
            snprintf(msg, size, "%s", why);
            goto end;
        }
    } else {
        say("saves: the console's own (the game runs in place of itself; no slot chosen for that): nothing swapped\n");
    }
    // Keep an exchange in the rollback-only phase throughout the system dialog.
    // Recheck the active host and storage after the user returns.
    AccountUid player = {0};
    if (g->require_user) {
        report_step = "Selecting a user";
        br_stage(report_step);
        const uint32_t status = g->select_user ?
            g->select_user(g->handoff_context, player.uid) : UINT32_MAX;
        if (status || !accountUidIsValid(&player)) {
            say("No user selected (0x%08x). Canceling before launch.\n", status);
            const int restored = br_lfs_put_back(true);
            if (restored < 0) snprintf(msg, size, "Launch canceled. Reopen BreRun to finish recovery.");
            else if (recovery_save_warning[0]) snprintf(msg, size, "%s", recovery_save_warning);
            else if (status) snprintf(msg, size, "User selection canceled or unavailable (0x%08x). Files restored.", status);
            else {
                snprintf(msg, size, "Launch canceled. Files restored.");
                result = 7;
            }
            goto end;
        }
        preview->user_selected = 1;
        report_step = "Rechecking storage and host after user selection";
        br_stage(report_step);
        say("System user selected for this launch.\n");
    }
    if (s.sdsaves && !sd_layered_ready(g, msg, size)) {
        br_lfs_put_back(true);
        goto end;
    }
    if (g->external && iz_external_image_check(g->paths_grant)) {
        const int recovered = br_lfs_put_back(true);
        snprintf(msg, size, "%s", recovered < 0 ?
            "The external host changed. Reopen BreRun to finish recovery." :
            "The external host changed. Files were restored. Reopen the external library.");
        goto end;
    }
    if (s.ini_fingerprint && !iz_path_observe(g->paths_grant).confirmed_paths) {
        br_lfs_put_back(true);
        snprintf(msg, size, IZ_PATH_CONFIRMATION_LOST);
        goto end;
    }
    if (!launch_host_ready(g)) {
        const int recovered = br_lfs_put_back(true);
        snprintf(msg, size, "%s", recovered < 0 ? "The host changed. Reopen BreRun to finish recovery." :
            "The host changed during preparation. Files were restored. Reopen BreRun and try again.");
        goto end;
    }
    reached_launch = true;
    if (!iz_write_launch_observation(g, preview, run, NULL, NULL,
                                     card_out ? "Prepared for a manual HOME launch." : IZ_LAUNCH_READY, mod_request, true))
        say("The per-game launch report could not be saved.\n");
    /* A successful restart can close this process before it regains control. */
    if (g->handoff) g->handoff(g->handoff_context, LFS_HANDOFF_READY);
    if (s.saves == 2) {
        // The slot may be exported only once everything is ready to hand over.
        s.saves = 1;
        if (!commit_swap_phase(&s)) {
            if (g->handoff) g->handoff(g->handoff_context, LFS_HANDOFF_DECLINED);
            br_lfs_put_back(true);
            reached_launch = false;
            snprintf(msg, size, "Could not commit the save journal. The game was not started.");
            goto end;
        }
    }
    if (card_out) {
        snprintf(msg, size, "%s is set up in place of %s, which isn't here now. In this order:\n1. Close this title: HOME, then X. Don't take "
                 "any game card out before it is closed.\n2. Insert the game card of %s (or download it).\n3. Start %s from HOME: it "
                 "starts %s.\nTo undo it instead, open BreRun again: it puts everything back.", g->name, dname, dname, dname, g->name);
        result = 1;
        goto end;
    }
    IzLaunchObservation before = {0}, after = {0};
    Result rc;
    iz_read_launch_observation(&before);
    if (g->require_user) {
        // A restart reuses the host context. A normal application request lets
        // the donor skip selection. Neither may replace a declined user launch.
        rc = appletRequestLaunchApplicationWithUserAndArgumentForDebug(donor, &player, 1, false, NULL, 0);
        if (R_SUCCEEDED(rc)) iz_read_launch_observation(&after);
        say("Switch 2 launch with selected user, donor %016llx, result 0x%08x\n", (unsigned long long)donor, rc);
    } else if (folder_of(donor) == folder_of(host)) {
        rc = appletRestartProgram(NULL, 0);
        if (R_SUCCEEDED(rc)) iz_read_launch_observation(&after);
        say("the program restarted (the same title): %x\n", rc);
        if (R_FAILED(rc)) {
            iz_read_launch_observation(&before);
            rc = appletRequestLaunchApplication(donor, NULL);
            if (R_SUCCEEDED(rc)) iz_read_launch_observation(&after);
            say("  asked to start it instead: %x\n", rc);
        }
    } else {
        rc = appletRequestLaunchApplication(donor, NULL);
        if (R_SUCCEEDED(rc)) iz_read_launch_observation(&after);
        say("asked the system to start %016llx: %x\n", (unsigned long long)donor, rc);
    }
    if (R_FAILED(rc) && g->handoff) g->handoff(g->handoff_context, LFS_HANDOFF_DECLINED);
    iz_write_launch_observation(g, preview, run, &before, &after, R_FAILED(rc) ?
                                "Horizon declined the launch request." : "Horizon accepted the launch request.", mod_request, R_SUCCEEDED(rc));
    if (R_FAILED(rc)) {
        if (g->require_user || lfs_native_switch2(g->title, g->kind)) {
            const int restored = br_lfs_put_back(true);
            snprintf(msg, size, "The system declined the donor launch (0x%08x). %s", rc,
                     restored < 0 ? "Donor recovery is pending. Reopen BreRun before playing." :
                     recovery_save_warning[0] ? recovery_save_warning : "Launch canceled. Donor restored.");
            goto end;
        }
        say("not started: the game stays in the donor's place\n");
        snprintf(msg, size, "%s is set up in place of %s, which couldn't be started from here. Close this title (HOME, then X), then start "
                 "%s from HOME: it starts %s. To undo it instead, open BreRun again.", g->name, dname, dname, g->name);
        result = 1;
        goto end;
    }
    say("Horizon accepted the launch request. Game startup and crashes are reported by Horizon.\n");
    result = 0;
end:
    if (report_started && !reached_launch) {
        char state[180];
        snprintf(state, sizeof state, "No launch request sent. Last step: %s. BreRun result %d.", report_step, result);
        if (!iz_write_launch_observation(g, donor_selected ? preview : &unresolved, expected_program,
                                         NULL, NULL, state, mod_request, false))
            say("The per-game launch report could not be saved.\n");
    }
    if (msg[0]) say("Result %d: %s\n", result, msg);
    if (log_file) {
        fclose(log_file);
        log_file = NULL;
        const size_t used = strlen(msg);
        if (report_started && result < 0 && used + sizeof "\nLog: " + (size_t)path_size <= size)
            snprintf(msg + used, size - used, "\nLog: %s", path);
    }
    return result;
}

#include "../recovery_details.inc"
