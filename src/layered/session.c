#include "session.h"
#include "../boot.h"
#include "../save_backup.h"
#include "../settings.h"
#include "../switch_archive.h"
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

#define GAME_ROOT "sdmc:/nx2-brerun/games"

#ifdef IZ_HAS_SWITCH1
static IzNszImport nsz_job;
static Thread nsz_worker;
#endif

void iz_layered_log_support(const char *app, const LfsSupport *support) {
    char path[512];
    if (!iz_sibling_path(app, IZ_LAYERED_STATUS_LOG, path, sizeof(path))) return;
    FILE *file = fopen(path, "w");
    if (!file) return;
    fprintf(file, "kaiHEN answered: %s\nProtocol: %d\nLayeredFS phase: %d\nLayeredFS usable: %s\n%s\n",
            support->answered ? "yes" : "no", support->protocol, support->phase,
            support->usable ? "yes" : "no", support->why);
    fclose(file);
}

static bool ready_folder(const char *directory) {
    struct stat status;
    return !mkdir(directory, 0777) || (errno == EEXIST && !stat(directory, &status) && S_ISDIR(status.st_mode));
}

bool iz_layered_game_data(const char *app, uint64_t title, bool switch1, char *out, size_t capacity) {
#ifdef IZ_HAS_SWITCH1
    if (switch1) {
        char shared[199];
        if (!iz_switch1_layered_location(app, title, out, capacity)) return false;
        struct stat st;
        /* Keep slots from earlier builds. A new LayeredFS game gets its own
           folder so there is no need to migrate its direct-loader data here. */
        if (lstat(out, &st) && errno == ENOENT &&
            iz_switch1_data_location(app, title, shared, sizeof shared) &&
            strlen(shared) < capacity &&
            !lstat(shared, &st) && S_ISDIR(st.st_mode))
            strcpy(out, shared);
        return true;
    }
#else
    (void)switch1;
#endif
    return iz_game_data_path(app, title, out, capacity);
}

static void data_path(IzLayeredSession *l, const char *app) {
    if (!iz_layered_game_data(app, l->id, l->nsz, l->data, 199)) l->data[0] = 0;
}

static void read_folder(IzLayeredSession *l, const char *app, const char *path) {
    if (!iz_layered_folder(path, &l->metadata) || !l->metadata.title) return;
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

static bool switch_import_paths(const char *imported, uint64_t title, char target[256], char image[544],
                                uint64_t *bytes) {
    uint64_t probed;
    if (!iz_probe_loose(imported, bytes, &probed) || probed != title || !*bytes) return false;
    Sha256Context hash;
    unsigned char digest[SHA256_HASH_SIZE];
    sha256ContextCreate(&hash);
    if (!nsz_identity(&hash, imported, "source.id", false) ||
        !nsz_identity(&hash, imported, "update.id", true)) return false;
    sha256ContextGetHash(&hash, digest);
    snprintf(target, 256, IZ_SWITCH_STAGE_ROOT "/%016llx-%016llx",
             (unsigned long long)title, (unsigned long long)iz_le64(digest));
    snprintf(image, 544, "%s/romfs.bin", imported);
    return true;
}

static bool switch_copy_ready(const char *target, const char *image, uint64_t title, uint64_t bytes,
                              IzLayeredMetadata *metadata, bool *borrow) {
    *borrow = iz_layered_switch_folder(target, image, metadata);
    return (*borrow || iz_layered_folder(target, metadata)) &&
        metadata->title == title && metadata->kind == 1 && metadata->bytes == bytes;
}

static void read_nsz(IzLayeredSession *l, const char *app) {
    l->nsz_cache[0] = l->nsz_target[0] = l->folder[0] = l->romfs_source[0] = 0;
    l->reuse_romfs = false;
    l->unpack_bytes = 0;
    uint64_t title, bytes;
    if (!iz_switch1_import(l->path, l->nsz_cache, &title)) {
        l->nsz_cache[0] = 0;
        if (!l->id) {
            IzSwitchArchivePreview archive;
            if (iz_switch1_archive_preview(l->path, l->keys, false, &archive) && archive.title >> 56 == 1) {
                l->id = archive.title;
                data_path(l, app);
            }
        }
        return;
    }
    l->id = title;
    l->keep_prepared = iz_layered_switch_pinned(title);
    l->metadata.kind = 1;
    data_path(l, app);
    char image[544];
    if (!switch_import_paths(l->nsz_cache, title, l->nsz_target, image, &bytes)) return;
    l->unpack_bytes = bytes;
    struct stat st;
    l->reuse_romfs = !lstat(image, &st) && S_ISREG(st.st_mode) && (uint64_t)st.st_size == bytes;
    IzLayeredMetadata metadata;
    bool borrow;
    if (switch_copy_ready(l->nsz_target, image, title, bytes, &metadata, &borrow)) {
        l->metadata = metadata;
        if (!metadata.save && !metadata.journal &&
            !iz_switch_save_allocation_read(l->nsz_cache, &l->metadata.save, &l->metadata.journal)) {
            IzSwitchArchivePreview archive;
            if (iz_switch1_archive_preview(l->path, l->keys, false, &archive) && archive.title == title) {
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
    if (!nsz_job.measure && (lfs_in_place() ||
        (l->replace_previous && !iz_layered_replace_switch(l->previous_copy.folder)))) {
        snprintf(nsz_job.error, sizeof nsz_job.error,
                 "Could not replace the selected copy. Restore the previous donor or check the copy's protection.");
        atomic_store_explicit(&nsz_job.finished, true, memory_order_release);
        return;
    }
    r129_iz_nsz_import(&nsz_job);
}

static bool start_nsz_import(IzLayeredSession *l, bool measure) {
    if (!l->keys[0]) {
        snprintf(l->message, sizeof l->message, "Put a readable prod.keys beside nx2-brerun.nro or in SD:/switch/.");
        return false;
    }
    nsz_job = (IzNszImport){.keys_path = l->keys, .measure = measure};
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

bool iz_layered_duplicate(uint64_t id, const char *version) {
    if (!id || !*version) return false;
    char path[256];
    snprintf(path, sizeof(path), GAME_ROOT "/%016llx", (unsigned long long)(id & ~UINT64_C(0xfff)));
    IzLayeredMetadata m;
    return iz_layered_folder(path, &m) && m.title == (id & ~UINT64_C(0xfff)) && !strcmp(m.version, version);
}

static LfsGame make_request(IzLayeredSession *l) {
    snprintf(l->slot, sizeof(l->slot), "%.*s/save-lfs-%u", 198, l->data, l->settings.slot);
    snprintf(l->self_slot, sizeof(l->self_slot), "%.*s/save-lfs-%u", 198, l->data, l->settings.self_slot);
    snprintf(l->mods, sizeof(l->mods), "%.*s/mods", 198, l->data);
    struct stat st;
    return (LfsGame){.home = l->folder, .romfs_source = l->romfs_source[0] ? l->romfs_source : NULL,
        .data = l->data, .saves = l->slot,
        .mods = !stat(l->mods, &st) && S_ISDIR(st.st_mode) ? l->mods : NULL,
        .name = l->name, .title = l->id, .kind = l->metadata.kind, .aspace = l->metadata.aspace,
        .save = l->metadata.save, .journal = l->metadata.journal, .mode = (int)l->settings.mode,
        .chosen = l->settings.donor, .self = l->settings.self, .whole = l->settings.whole,
        .self_saves = l->settings.self_slot ? l->self_slot : NULL,
        .card_save = iz_layered_slot_size(l->slot), .ngc = l->settings.ngc,
        .warned = l->save_ok, .bits_ok = l->bits_ok, .svc_ok = l->services_ok};
}

void iz_layered_preview(IzLayeredSession *l) {
    memset(&l->preview, 0, sizeof(l->preview));
    l->preview_ready = true;
    if (!l->support.usable || !l->folder[0] || !l->data[0]) return;
    const LfsGame game = make_request(l);
    lfs_preview(&game, &l->preview);
}

void iz_layered_open(IzLayeredSession *l, const char *app, const char *path, const char *name,
                     uint64_t id, bool archive, bool direct, bool nsz) {
    LfsSupport support = l->support;
    memset(l, 0, sizeof(*l));
    l->support = support;
    l->id = id & ~UINT64_C(0xfff);
    l->metadata.aspace = -1;
    l->archive = archive;
    l->direct = direct;
    l->nsz = nsz;
    if (nsz) l->metadata.kind = 1;
    l->cursor = IZ_LAYERED_ROWS - 1;
    snprintf(l->path, sizeof(l->path), "%s", path);
    snprintf(l->name, sizeof(l->name), "%s", name);
    if (archive || nsz) iz_find_import_keys(app, l->keys, sizeof(l->keys));
    data_path(l, app);
    if (!iz_sibling_path(app, ".launch", l->settings_root, sizeof(l->settings_root))) l->settings_root[0] = 0;
    iz_layered_settings_read(l->settings_root, &l->defaults);
    l->defaults.slot = iz_load_library_settings().save_slot;
    if (l->support.usable) {
#ifdef IZ_HAS_SWITCH1
        if (nsz) read_nsz(l, app);
        else
#endif
        if (archive) read_extraction(l, app);
        else read_folder(l, app, path);
    }
    const bool saved = iz_layered_settings_read(l->data, &l->settings);
    if (!saved) l->settings = l->defaults;
    if (nsz) {
        l->settings.method = IZ_LAYERED_ENABLED;
        if (!saved) {
            l->settings.self = false;
            l->settings.mode = IZ_DONOR_AUTO;
            l->settings.donor = 0;
        }
        l->keep_prepared = iz_layered_switch_pinned(l->id);
    }
    if (!nsz) iz_layered_preview(l);
}

bool iz_layered_save_game_settings(IzLayeredSession *l) {
    return l->data[0] && iz_layered_settings_write(l->data, &l->settings) &&
        (!l->nsz || iz_layered_set_switch_pinned(l->id, l->keep_prepared));
}

void iz_layered_choose_archive(IzLayeredSession *l, const char *app) {
    l->id = l->archive_title = l->choices[l->cursor].title;
    l->unpack_bytes = l->copy_bytes = l->choices[l->cursor].bytes;
    l->free_known = iz_layered_free_space(&l->free_bytes);
    if (l->choices[l->cursor].name[0])
        snprintf(l->name, sizeof(l->name), "%s", l->choices[l->cursor].name);
    data_path(l, app);
    read_extraction(l, app);
    if (!iz_layered_settings_read(l->data, &l->settings)) l->settings = l->defaults;
    iz_layered_preview(l);
    l->screen = l->folder[0] ? IZ_LFS_SETTINGS : IZ_LFS_EXTRACT;
    l->cursor = IZ_LAYERED_ROWS - 1;
}

void iz_layered_measure_import(IzLayeredSession *l) {
#ifdef IZ_HAS_SWITCH1
    l->copy_estimate = (IzCopyEstimate){0};
    l->screen = start_nsz_import(l, true) ? IZ_LFS_EXTRACTING : IZ_LFS_MESSAGE;
#else
    l->screen = IZ_LFS_MESSAGE;
#endif
}

void iz_layered_begin_unpack(IzLayeredSession *l) {
    l->copy_estimate = (IzCopyEstimate){0};
    l->extraction = (IzLayeredProgress){0};
#ifdef IZ_HAS_SWITCH1
    if (l->nsz) {
        bool started = false;
        if (!l->nsz_cache[0]) {
            started = start_nsz_import(l, false);
        } else if (!l->nsz_target[0]) {
            snprintf(l->message, sizeof l->message, "The matching Switch import has incomplete ExeFS or RomFS files.");
        } else if (!ready_folder("sdmc:/nx2-brerun") || !ready_folder(IZ_SWITCH_STAGE_ROOT)) {
            snprintf(l->message, sizeof l->message, "Could not create the LayeredFS copy directory.");
        } else {
            struct stat st;
            if (!lstat(l->nsz_target, &st) || errno != ENOENT)
                snprintf(l->message, sizeof l->message, "An incomplete LayeredFS copy is already present. Restore any previous donor session before retrying.");
            else started = iz_layered_stage_switch(l->nsz_cache, l->nsz_target, l->id, l->unpack_bytes,
                                                  l->name, l->replace_previous ? l->previous_copy.folder : "",
                                                  l->message, sizeof l->message);
        }
        if (started && !l->nsz_importing) l->extraction = (IzLayeredProgress){.stage = "Preparing the LayeredFS copy"};
        l->screen = started ? IZ_LFS_EXTRACTING : IZ_LFS_MESSAGE;
        return;
    }
#endif
    if (!l->id || !l->data[0] || !ready_folder("sdmc:/nx2-brerun") || !ready_folder(GAME_ROOT)) {
        snprintf(l->message, sizeof(l->message), "Could not create the extraction folder on the SD card.");
    } else {
        char destination[256];
        snprintf(destination, sizeof(destination), GAME_ROOT "/%016llx", (unsigned long long)l->id);
        if (iz_layered_unpack(l->path, destination, l->keys, l->archive_title, l->message, sizeof(l->message))) {
            l->screen = IZ_LFS_EXTRACTING;
            return;
        }
    }
    l->screen = IZ_LFS_MESSAGE;
}

static void finish_unpack(IzLayeredSession *l, const char *app) {
    if (l->nsz) {
        char path[512];
        if (iz_sibling_path(app, "layered-prepare.log", path, sizeof path)) {
            FILE *log = fopen(path, "w");
            if (log) {
                fprintf(log, "Game %016llx\nImport: %s\nOutput: %s\nStage: %s\nCopied: %llu/%llu\nResult: %s\n",
                        (unsigned long long)l->id, l->nsz_cache, l->nsz_target, l->extraction.stage,
                        (unsigned long long)l->extraction.done, (unsigned long long)l->extraction.total,
                        l->extraction.error[0] ? l->extraction.error : "copy complete");
                fclose(log);
            }
        }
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
            if (!l->nsz) iz_layered_preview(l);
            l->screen = IZ_LFS_SETTINGS;
            return;
        }
        snprintf(l->message, sizeof(l->message), "The extracted folder has no readable game metadata.");
    }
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
        l->replace_previous = false;
        if (nsz_job.succeeded && !atomic_load_explicit(&nsz_job.cancelled, memory_order_relaxed)) {
            if (nsz_job.measure) {
                l->import_bytes = nsz_job.required_bytes;
                l->screen = IZ_LFS_SETTINGS;
                return true;
            }
            const uint64_t prior_id = l->id;
            read_nsz(l, app);
            IzLayeredSettings saved;
            if (prior_id != l->id && iz_layered_settings_read(l->data, &saved)) {
                if (!l->settings_only) {
                    saved.mode = l->settings.mode;
                    saved.donor = l->settings.donor;
                }
                l->settings = saved;
                l->settings.method = IZ_LAYERED_ENABLED;
            }
            if (l->nsz_target[0]) {
                l->screen = IZ_LFS_SETTINGS;
                return true;
            }
            snprintf(l->message, sizeof l->message, "A verified 64-bit Switch import could not be opened.");
        } else {
            snprintf(l->message, sizeof l->message, "%s",
                     atomic_load_explicit(&nsz_job.cancelled, memory_order_relaxed) ? "Import cancelled." :
                     nsz_job.error[0] ? nsz_job.error : "The Switch game import did not complete.");
        }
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

int iz_layered_start(IzLayeredSession *l, const char *app) {
    if (!l->data[0] || !l->folder[0] || !ready_folder(l->data)) {
        snprintf(l->message, sizeof(l->message), "Could not open the game's data or content folder.");
        return -1;
    }
    if (l->nsz) {
        if (!l->settings_only && !iz_layered_settings_write(l->data, &l->settings)) {
            snprintf(l->message, sizeof l->message, "Could not save the selected donor.");
            return -1;
        }
        if (lfs_put_back(l->message, sizeof l->message) < 0) return -1;
    }
    LfsGame game = make_request(l);
    if (l->nsz)
        game.language = iz_game_language_code(iz_switch1_game_language(app, l->id));
    if (l->preview.donor) {
        game.mode = IZ_DONOR_TITLE;
        game.chosen = l->preview.donor;
    }
    return lfs_launch(&game, l->message, sizeof(l->message));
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
    char source[512];
    const bool found =
#ifdef IZ_HAS_SWITCH1
        l->nsz ? iz_switch1_save_source(app, l->id, source, sizeof source) :
#endif
        iz_game_save_path(app, l->id, source, sizeof source);
    if (!l->data[0] || !found) {
        snprintf(l->message, sizeof(l->message), "The game must have a known title ID to copy its save.");
        return;
    }
    const unsigned slot = l->preview.self && l->settings.self_slot ? l->settings.self_slot : l->settings.slot;
    snprintf(l->slot, sizeof(l->slot), "%.*s/save-lfs-%u", 198, l->data, slot);
    struct stat st;
    if (!lstat(l->slot, &st)) {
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
    const IzSaveBackupResult copied = iz_import_save_slot(source, l->slot, names, count);
    const char *message = copied == IZ_SAVE_BACKUP_DONE ? "Direct-loader save copied to the selected LayeredFS slot." :
        copied == IZ_SAVE_BACKUP_EMPTY ? "There is no direct-loader save to copy." :
        "The save could not be copied. Check that the card is writable and the slot is unused.";
    snprintf(l->message, sizeof(l->message), "%s", message);
    if (copied == IZ_SAVE_BACKUP_DONE) iz_layered_preview(l);
}
