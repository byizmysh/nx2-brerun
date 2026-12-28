#include "host_graphics.h"
#include "mod_archive.h"
#include "nsp_convert.h"
#include "nsp_progress.h"
#include "layered/file_return.h"
#include "layered/return_snapshot.h"
#include "layered/session.h"
#include "library_cache.h"
#include "save_history_menu.h"
#include "settings.h"
#include "content_grid.h"

#include <assert.h>
#include <unistd.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

typedef uint64_t u64;
typedef int Result;
typedef int Mutex;
typedef IzLibraryEntry Entry;
typedef struct {
    pthread_t id;
    void (*run)(void *);
    void *context;
    bool created, started;
} Thread;

#include "types.inc"
#include "switch_archive_internal.h"
#include "switch1/archive_preview.h"
#include "switch1/content_menu.h"
#include <stdlib.h>

typedef struct {
    LayeredWork layered_work;
    Entry options_game, layered_entry;
    IzDirectBackups direct_backups;
    unsigned direct_cursor;
    bool recovery_retry, switch_saves_loading;
    IzSaveBackupResult backup_result;
    char backup_label[IZ_SAVE_BACKUP_LABEL_SIZE];
    IzLayeredSession layered;
    IzReturnSnapshot return_snapshot;
    char return_snapshot_message[128];
    int mod_files;
    char switch_update_name[512], switch_update_source[512], switch_update_error[192], switch_keys[512];
    uint64_t switch_update_bytes, switch_update_title, switch_update_member;
    uint32_t switch_update_version;
    char switch_update_display_version[17];
    bool switch_update_imported, switch_update_embedded, switch_update_toggle, switch_update_enabled, transfer_refresh;
    Dialog content_return;
    bool settings_error, layered_exit, backup_queued, mod_transfer_requested, mod_usb_requested;
    struct { bool mod_return, mod_changed; char mod_focus[96]; } external;
    HistoryAction history_job;
    unsigned history_target, history_slot;
    char history_message[180], history_source[512];
    struct { bool progress_screens; } original_global_settings;
    unsigned game_option;
    struct { bool active; } layered_options;
    Dialog dialog, layered_parent;
} Browser;

enum { HidNpadButton_A = 1, HidNpadButton_B = 2, HidNpadButton_ZL = 4, HidNpadButton_Plus = 8, HidNpadButton_X = 16, grid_up = 32, grid_down = 64, HidNpadButton_Left = 128, HidNpadButton_Right = 256, HidNpadButton_L = 512, HidNpadButton_R = 1024, HidNpadButton_Y = 2048, HidNpadButton_Minus = 4096 };
#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_FAILED(rc) ((rc) != 0)

static pthread_t controller;
static atomic_bool blocked, hold, joining;
static atomic_uint imports, history_saves, history_targets;
static atomic_uint_fast64_t extra_ticks;
static const char *blocked_leaf, *unreadable_item, *blocked_stat;
static bool sleep_disabled, fail_create, fail_start;
static bool return_pending;
static bool recovery_pending;
int lfs_in_place(void) { return recovery_pending; }
static unsigned creates, starts, joins, closes, disables, enables;

static void poll_pause(void) {
    nanosleep(&(const struct timespec){.tv_nsec = 1000000}, NULL);
}

static IzSaveBackupResult next_backup;
static unsigned backup_runs;
IzSaveBackupResult iz_direct_list(const char *self, uint64_t id, IzDirectBackups *list) {
    assert(self && id == 99);
    list->items = calloc(2, sizeof *list->items);
    assert(list->items);
    list->items[1].slot = 4;
    list->count = 2;
    list->target = 3;
    return IZ_SAVE_BACKUP_DONE;
}
IzSaveBackupResult iz_direct_duplicate(const char *self, uint64_t id, unsigned slot, unsigned *to) {
    assert(self && id && slot && to); *to=3; return IZ_SAVE_BACKUP_DONE;
}
IzSaveBackupResult iz_direct_restore(const char *self, uint64_t id, const IzDirectBackup *copy, unsigned slot) {
    assert(self && id == 99 && copy->slot == 4 && slot == 3);
    return IZ_SAVE_BACKUP_DONE;
}
IzSaveBackupResult iz_backup_saves(const char *self, uint64_t title, char label[IZ_SAVE_BACKUP_LABEL_SIZE]) {
    assert(!pthread_equal(controller, pthread_self()) && title == 99 && self);
    ++backup_runs;
    atomic_store(&blocked, true);
    while (atomic_load(&hold)) poll_pause();
    strcpy(label, "direct/slot-1/example");
    return next_backup;
}

static bool reject_network, owns_network, checking_test;
static unsigned staged, resized, owners, releases;
static int check_error;
bool iz_network_acquire(void) {
    assert(pthread_equal(controller, pthread_self()) && !owns_network);
    if (reject_network) return false;
    ++owners;
    return owns_network = true;
}
void iz_network_release(void) {
    assert(pthread_equal(controller, pthread_self()) && owns_network);
    ++releases; owns_network = false;
}
int iz_external_recheck_for_launch(IzExternalKind kind, const char *endpoint, const IzExternalGame *game,
                                   const char *folder, bool (*cancel)(void *), void *ctx) {
    assert(checking_test && !pthread_equal(controller, pthread_self()) && game->title && folder[0]);
    assert((kind == IZ_EXTERNAL_PC) == owns_network && (kind == IZ_EXTERNAL_PC) == !!endpoint[0]);
    atomic_store(&blocked, true);
    while (atomic_load(&hold) && !cancel(ctx)) poll_pause();
    return cancel(ctx) ? ECANCELED : check_error;
}
static void layered_launch_error(IzLayeredSession *l) { assert(checking_test && l->message[0]); }
#include "check_cancelled.inc"
static bool has_suffix(const char *path, const char *suffix) {
    const size_t path_len = strlen(path), suffix_len = strlen(suffix);
    return path_len >= suffix_len && !strcmp(path + path_len - suffix_len, suffix);
}

DIR *__real_opendir(const char *);
DIR *__wrap_opendir(const char *path) {
    if (blocked_leaf && has_suffix(path, blocked_leaf)) {
        assert(!pthread_equal(pthread_self(), controller));
        atomic_store(&blocked, true);
        while (atomic_load(&hold)) poll_pause();
    }
    return __real_opendir(path);
}

int __real_lstat(const char *, struct stat *);
int __wrap_lstat(const char *path, struct stat *info) {
    if (blocked_stat && has_suffix(path, blocked_stat)) {
        assert(!pthread_equal(pthread_self(), controller));
        atomic_store(&blocked, true);
        while (atomic_load(&hold)) poll_pause();
    }
    if (unreadable_item && has_suffix(path, unreadable_item)) {
        assert(!pthread_equal(pthread_self(), controller));
        errno = EIO;
        return -1;
    }
    return __real_lstat(path, info);
}

static uint64_t armGetSystemTick(void) {
    struct timespec ts;
    assert(!clock_gettime(CLOCK_MONOTONIC, &ts));
    return (uint64_t)ts.tv_sec * 1000000000 + ts.tv_nsec + atomic_load(&extra_ticks);
}
static uint64_t armTicksToNs(uint64_t ticks) { return ticks; }
static void mutexInit(Mutex *mutex) { (void)mutex; }
static void mutexLock(Mutex *mutex) { (void)mutex; }
static void mutexUnlock(Mutex *mutex) { (void)mutex; }
static Result appletIsAutoSleepDisabled(bool *disabled) {
    *disabled = sleep_disabled;
    return 0;
}
static Result appletSetAutoSleepDisabled(bool disabled) {
    if (disabled) ++disables;
    else ++enables;
    sleep_disabled = disabled;
    return 0;
}

bool iz_return_pending(void) { return return_pending; }

static Result threadCreate(Thread *t, void (*run)(void *), void *context,
                           void *stack, size_t size, int priority, int core) {
    (void)stack; (void)size; (void)priority; (void)core;
    assert(!t->created);
    ++creates;
    if (fail_create) return EIO;
    t->created = true;
    t->run = run;
    t->context = context;
    return 0;
}
static void *launch(void *input) {
    Thread *t = input;
    t->run(t->context);
    return NULL;
}
static Result threadStart(Thread *t) {
    assert(t->created && !t->started);
    const Browser *b = t->context;
    assert(b->dialog == DIALOG_LAYERED_WAIT && b->layered_work.active);
    ++starts;
    if (fail_start) return EIO;
    const Result result = pthread_create(&t->id, NULL, launch, t);
    t->started = R_SUCCEEDED(result);
    return result;
}
static void threadWaitForExit(Thread *t) {
    assert(t->started);
    ++joins;
    atomic_store(&joining, true);
    assert(!pthread_join(t->id, NULL));
    t->started = false;
}
static void threadClose(Thread *t) {
    assert(t->created && !t->started);
    ++closes;
    t->created = false;
}

static bool layered_donor_progress(LayeredAction action) { (void)action; return false; }
void lfs_hooks(void *work, void (*line)(void *, const char *), void (*file)(void *, const char *)) {
    assert(!work && !line && !file);
}
static IzLibraryFocus capture_launch_focus(Browser *b, const char *path) {
    (void)b; (void)path;
    assert(checking_test);
    return (IzLibraryFocus){0};
}
static void recovery_interrupted(Browser *b, const char *self, const char *note) {
    (void)b; (void)self; (void)note;
    assert(false);
}
static void notice(Browser *b, const char *note) { (void)b; (void)note; assert(false); }
static void layered_back(Browser *b) { assert(iz_layered_back(&b->layered)); }
bool iz_home_visit_active_packs(const char *data, uint64_t program, void (*visit)(void *, const char *), void *ctx) {
    (void)visit; (void)ctx;
    assert(data && program == UINT64_C(0x0100000000004000));
    return true;
}
#include "home_refresh.inc"
static void layered_progress_file(void *work, const char *path) { (void)work; (void)path; }
static void layered_progress_line(void *work, const char *line) {
    (void)work; assert(line && *line && !pthread_equal(pthread_self(), controller));
}
static void cancel_modfiles_read(int *reader) { (void)reader; assert(false); }
static const char *ui_label(const char *text) { return text; }

void iz_layered_import(IzLayeredSession *l, const char *self) {
    assert(!pthread_equal(pthread_self(), controller));
    assert(self && !strncmp(self, "sdmc:/", 6) && l->settings.slot == 3);
    atomic_fetch_add(&imports, 1);
    char path[512];
    const int size = snprintf(path, sizeof path, "%s/save-import", l->data);
    assert(size > 0 && (size_t)size < sizeof path);
    DIR *dir = opendir(path);
    assert(dir && !closedir(dir));
    snprintf(l->message, sizeof l->message, "Import completed for slot %u.", l->settings.slot);
}

static bool history_job_in_background(HistoryAction job) {
    return job == HISTORY_SNAPSHOT || job == HISTORY_RESTORE || job == HISTORY_EXPORT;
}
static void history_run_job(Browser *b, const char *self) {
    assert(!pthread_equal(pthread_self(), controller));
    assert(b->dialog == DIALOG_LAYERED_WAIT && b->history_job == HISTORY_RESTORE);
    assert(!strcmp(self, "sdmc:/switch/nx2-brerun/nx2-brerun.nro"));
    assert(!strcmp(b->history_source, "sdmc:/switch/nx2-brerun/history-source"));
    assert(b->history_target == 4 && b->history_slot == 2);
    atomic_fetch_add(&history_saves, 1);
    char path[512];
    assert(snprintf(path, sizeof path, "%s/history-save", b->layered.data) < (int)sizeof path);
    DIR *dir = opendir(path);
    assert(dir && !closedir(dir));
    b->history_job = HISTORY_NO_ACTION;
    strcpy(b->history_message, "History save completed.");
}
static void history_restore_targets(Browser *b, const char *self) {
    assert(!pthread_equal(pthread_self(), controller));
    assert(b->dialog == DIALOG_LAYERED_WAIT && b->history_job == HISTORY_NO_ACTION);
    assert(!strcmp(self, "sdmc:/switch/nx2-brerun/nx2-brerun.nro"));
    assert(!strcmp(b->history_source, "sdmc:/switch/nx2-brerun/history-source"));
    assert(b->history_slot == 2);
    atomic_fetch_add(&history_targets, 1);
    char path[512];
    assert(snprintf(path, sizeof path, "%s/history-targets", b->layered.data) < (int)sizeof path);
    DIR *dir = opendir(path);
    assert(dir && !closedir(dir));
    b->history_target = 4;
    strcpy(b->history_message, "History targets ready.");
}

#include "pages.inc"
#include "actions.inc"
#define IZ_HAS_SWITCH1
#include "update_archive.inc"
#undef IZ_HAS_SWITCH1
static bool different_revision;
static bool update_metadata_failure, update_version_missing, update_cache_ready;
bool iz_switch1_update_preview(const char *source, const char *keys, IzSwitchArchivePreview *out) {
    assert(!pthread_equal(controller,pthread_self())); (void)source; (void)keys;
    *out = (IzSwitchArchivePreview){.title=UINT64_C(0x0100000000001000),.update_version=65536};
    char path[512];if (different_revision && iz_archive_find_update_source(source,path)==1 && strstr(path,".nsz")) out->update_version=131072;
    if (!update_version_missing) strcpy(out->update_display_version, "1.3.0");
    return !update_metadata_failure;
}
bool iz_switch1_import_member(const char *source, uint64_t member, char folder[512], uint64_t *title, unsigned char *flags) {
    (void)member; (void)flags;
    (void)source; (void)folder; (void)title; return update_cache_ready;
}
#include "update_read.inc"
bool iz_switch1_member_preview(const char *source,const char *keys,uint64_t member,bool cover,bool inspect,const char *patch,IzSwitchArchivePreview *out) {
    assert(!member && !cover && inspect);
    if (!patch) return iz_switch1_update_preview(source,keys,out);
    bool ok=iz_switch1_update_preview(source,keys,out);
    out->update_version=different_revision && strstr(patch,".nsz") ? 131072 : 65536;
    return ok;
}
static bool switch1_can_direct(const Entry *game) { return game->title_id && strstr(game->name,".nsp"); }
#include "switch1/content_worker.inc"

static void run_layered_work(void *argument) {
    Browser *b = argument;
    LayeredWork *work = &b->layered_work;
    IzLayeredSession *l = &b->layered;
    switch (work->action) {
#include "reads.inc"
#include "update_jobs.inc"
#include "install.inc"
#include "direct_backup.inc"
#include "import_save.inc"
#include "history_save.inc"
#include "history_targets.inc"
#include "external_check.inc"
        case LAYERED_LAUNCH: assert(checking_test && !owns_network); ++staged; break;
        case LAYERED_ENLARGE: assert(checking_test && !owns_network); ++resized; break;
        case LAYERED_RETURN_FILES:
        case LAYERED_RESTORE:
        case LAYERED_RETURN_SNAPSHOT:
            assert(!pthread_equal(pthread_self(), controller));
            break;
        default: assert(false);
    }
#include "complete_worker.inc"
}

#include "schedule.inc"
#include "finish_mod_refresh.inc"
static void archive_prepare_next(Browser *b,const char *s){(void)b;(void)s;assert(0);}

static bool update_layered_work(Browser *b, const char *self, u64 keys) {
    (void)self;
    LayeredWork *work = &b->layered_work;
    IzLayeredSession *l = &b->layered;
#include "poll.inc"
    switch (work->action) {
#include "show_lists.inc"
#include "show_update.inc"
#include "show_install.inc"
#include "show_direct_backup.inc"
#include "show_import.inc"
#include "show_history_save.inc"
#include "show_history_targets.inc"
#include "show_external_check.inc"
        case LAYERED_LAUNCH: assert(checking_test); break;
        default: assert(false);
    }
    return true;
}

static void request_list(Browser *b, const char *self, u64 keys) {
    (void)self;
    IzLayeredSession *l = &b->layered;
    switch (l->cursor) {
#include "mods_row.inc"
        default: assert(false);
    }
}

static bool request_profiles(Browser *b, const char *self, u64 keys) {
    IzLayeredSession *l = &b->layered;
#include "profiles_button.inc"
    return false;
}

static void request_import_row(Browser *b, u64 keys) {
    IzLayeredSession *l = &b->layered;
    switch (l->cursor) {
#include "import_row.inc"
        default: assert(false);
    }
}

static bool update_layered(Browser *b, const char *self, u64 keys) {
    IzLayeredSession *l = &b->layered;
#include "mod_zip_upload.inc"
#include "import_back.inc"
#include "mods_menu.inc"
#include "mod_delete_buttons.inc"
#include "atmosphere_button.inc"
#define request_modfiles(...) ((void)0)
#include "mod_tools.inc"
#undef request_modfiles
    const bool accept = keys & HidNpadButton_A;
    switch (l->screen) {
        case IZ_LFS_SETTINGS:
            request_import_row(b, keys);
            break;
#include "import_confirm.inc"
#include "mod_cards.inc"
        default: return false;
    }
    return keys != 0;
}

static bool update_content(Browser *b, const char *self, u64 keys) {
#include "update_buttons.inc"
    return false;
}

static void *network;
static bool start_transfer(void *owner, Browser *b, const char *self, bool mods) {
    (void)owner; (void)self; assert(mods); b->dialog = DIALOG_TRANSFER; return true;
}
static void open_usb_mod_picker(Browser *b, void *owner) {
    (void)owner;
    assert(b->layered.screen == IZ_LFS_MOD_UPLOAD);
    b->dialog = DIALOG_EXTERNAL_GAMES;
}
enum { GAME_OPTION_SAVES=1 };
static void open_saves(Browser *b) { b->dialog = DIALOG_SWITCH_SAVES; }
static bool save_layered_options(Browser *b){(void)b;assert(0);return false;}
static void layered_settings_changed(IzLayeredSession *l){(void)l;assert(0);}
static void close_layered_options_editor(Browser *b){(void)b;assert(0);}
static void open_layered_game_options(Browser *b){(void)b;assert(0);}
bool iz_layered_settings_write(const char *p,const IzLayeredSettings *s){(void)p;(void)s;assert(0);return false;}
#include "layered/edit_input.inc"
static bool poll_import_dialog(Browser *b, const char *self, u64 keys) {
#include "dialog_dispatch.inc"
    return false;
}

static bool settings_dirty(const Browser *b) { (void)b; return false; }
static void confirm_game_settings(Browser *b, bool leave) { (void)b; (void)leave; assert(false); }

static bool launcher_requests_exit(Browser *fixture, u64 keys) {
    bool dirty = false, return_to_launcher = false;
    // No active receiver in this fixture. The delayed exit path is covered
    // by series_transfer_lifecycle.py with a pending receiver thread.
#define request_receiver_stop(owner,browser,action) false
#define b (*fixture)
    do {
#include "launcher_exit.inc"
    } while (false);
#undef b
#undef request_receiver_stop
present:
    (void)dirty;
    return return_to_launcher;
}

static void stop_fixture_work(Browser *fixture) {
#define b (*fixture)
#include "worker_shutdown.inc"
#undef b
}

static void wait_for_read(void) {
    for (unsigned i = 0; i < 3000 && !atomic_load(&blocked); ++i) poll_pause();
    assert(atomic_load(&blocked));
}

static void wait_for_completion(Browser *b) {
    for (unsigned i = 0; i < 3000; ++i) {
        update_layered_work(b, b->layered_work.self, 0);
        if (!b->layered_work.active) return;
        poll_pause();
    }
    assert(false);
}

static void stall(const char *leaf) {
    blocked_leaf = leaf;
    atomic_store(&blocked, false);
    atomic_store(&hold, true);
}

static void *release_during_join(void *unused) {
    (void)unused;
    for (unsigned i = 0; i < 3000 && !atomic_load(&joining); ++i) poll_pause();
    assert(atomic_load(&joining) && atomic_load(&hold));
    atomic_store(&hold, false);
    return NULL;
}

static void open_import(Browser *b, const char *self) {
    assert(b->dialog == DIALOG_LAYERED && b->layered.screen == IZ_LFS_SETTINGS);
    assert(poll_import_dialog(b, self, HidNpadButton_A));
    assert(b->layered.screen == IZ_LFS_CONFIRM_IMPORT);
}

static void check_import_work(Browser *b, const char *self) {
    IzLayeredSession *l = &b->layered;
    b->dialog = DIALOG_LAYERED;
    l->screen = IZ_LFS_SETTINGS;
    l->cursor = IZ_LAYERED_IMPORT_ROW;
    l->history_count = 0;
    l->settings.slot = 3;
    l->message[0] = 0;
    open_import(b, self);
    assert(poll_import_dialog(b, self, HidNpadButton_B));
    assert(l->screen == IZ_LFS_SETTINGS && atomic_load(&imports) == 0);

    stall("/save-import");
    open_import(b, self);
    const unsigned start_before = starts, create_before = creates, join_before = joins;
    const unsigned disable_before = disables, enable_before = enables;
    assert(poll_import_dialog(b, self, HidNpadButton_A));
    assert(b->dialog == DIALOG_LAYERED_WAIT && b->layered_work.active && b->layered_work.compact_progress);
    assert(sleep_disabled && b->layered_work.restore_sleep);
    wait_for_read();
    start_layered_work(b, self, LAYERED_IMPORT_SAVE);
    static const u64 held[] = {HidNpadButton_A, HidNpadButton_B, HidNpadButton_Plus,
                               HidNpadButton_A | HidNpadButton_B, 0};
    for (unsigned i = 0; i < 1000; ++i) {
        const u64 keys = held[i % (sizeof held / sizeof *held)];
        assert(!launcher_requests_exit(b, keys));
        poll_import_dialog(b, self, keys);
    }
    atomic_fetch_add(&extra_ticks, UINT64_C(1000000000));
    assert(poll_import_dialog(b, self, 0) && b->layered_work.seconds >= 1);
    assert(atomic_load(&hold) && starts == start_before + 1 && creates == create_before + 1);
    assert(atomic_load(&imports) == 1 && joins == join_before && !b->layered_work.back_requested);
    assert(b->dialog == DIALOG_LAYERED_WAIT && l->screen == IZ_LFS_CONFIRM_IMPORT && l->settings.slot == 3);
    atomic_store(&hold, false);
    wait_for_completion(b);
    assert(!sleep_disabled && disables == disable_before + 1 && enables == enable_before + 1);
    assert(joins == join_before + 1 && b->dialog == DIALOG_LAYERED && l->screen == IZ_LFS_MESSAGE);
    assert(!strcmp(l->message, "Import completed for slot 3."));
    assert(poll_import_dialog(b, self, HidNpadButton_B));
    assert(l->screen == IZ_LFS_SETTINGS && l->cursor == IZ_LAYERED_IMPORT_ROW && !l->history_count);

    for (unsigned fail = 0; fail < 2; ++fail) {
        const unsigned old_creates = creates, old_starts = starts, old_closes = closes;
        const unsigned old_joins = joins, old_disables = disables, old_enables = enables;
        open_import(b, self);
        fail_create = fail == 0;
        fail_start = fail == 1;
        assert(poll_import_dialog(b, self, HidNpadButton_A));
        fail_create = fail_start = false;
        assert(creates == old_creates + 1 && starts == old_starts + fail && closes == old_closes + fail);
        assert(joins == old_joins && disables == old_disables + fail && enables == old_enables + fail && !sleep_disabled);
        assert(!b->layered_work.active && b->dialog == DIALOG_LAYERED && atomic_load(&imports) == 1);
        assert(l->screen == IZ_LFS_MESSAGE && strstr(l->message, "Could not start"));
        assert(poll_import_dialog(b, self, HidNpadButton_B) && l->screen == IZ_LFS_CONFIRM_IMPORT);
        assert(poll_import_dialog(b, self, HidNpadButton_B) && l->screen == IZ_LFS_SETTINGS);
    }

    sleep_disabled = true; // An active transfer already owns this flag.
    const unsigned shared_disables = disables, shared_enables = enables;
    open_import(b, self);
    assert(poll_import_dialog(b, self, HidNpadButton_A));
    wait_for_completion(b);
    assert(sleep_disabled && disables == shared_disables && enables == shared_enables);
    assert(poll_import_dialog(b, self, HidNpadButton_A) && l->screen == IZ_LFS_SETTINGS);
    sleep_disabled = false;

    stall("/save-import");
    open_import(b, self);
    const unsigned shutdown_joins = joins, shutdown_closes = closes;
    const unsigned shutdown_disables = disables, shutdown_enables = enables;
    assert(poll_import_dialog(b, self, HidNpadButton_A));
    wait_for_read();
    atomic_store(&joining, false);
    pthread_t release;
    assert(!pthread_create(&release, NULL, release_during_join, NULL));
    stop_fixture_work(b);
    assert(!pthread_join(release, NULL));
    assert(!b->layered_work.active && !b->layered_work.thread.created && atomic_load(&imports) == 3);
    assert(joins == shutdown_joins + 1 && closes == shutdown_closes + 1);
    assert(!sleep_disabled && disables == shutdown_disables + 1 && enables == shutdown_enables + 1);
    assert(!strcmp(l->message, "Import completed for slot 3."));
}

static void check_history_work(Browser *b, const char *self) {
    b->dialog = DIALOG_SAVE_HISTORY;
    b->history_job = HISTORY_RESTORE;
    b->history_slot = 2;
    b->history_target = 4;
    strcpy(b->history_source, "sdmc:/switch/nx2-brerun/history-source");
    strcpy(b->history_message, "Restoring and verifying all profiles...");

    stall("/history-save");
    const unsigned before_creates = creates, before_starts = starts, before_joins = joins;
    const unsigned before_disables = disables, before_enables = enables;
    start_layered_work(b, self, LAYERED_HISTORY_SAVE);
    assert(b->dialog == DIALOG_LAYERED_WAIT && b->layered_work.active && b->layered_work.compact_progress);
    assert(b->layered_work.previous == DIALOG_SAVE_HISTORY && b->layered_work.restore_sleep && sleep_disabled);
    wait_for_read();
    start_layered_work(b, self, LAYERED_HISTORY_SAVE);
    static const u64 held[] = {HidNpadButton_A, HidNpadButton_B, HidNpadButton_Plus, 0};
    for (unsigned i = 0; i < 1000; ++i) {
        assert(!launcher_requests_exit(b, held[i % (sizeof held / sizeof *held)]));
        update_layered_work(b, self, held[i % (sizeof held / sizeof *held)]);
    }
    assert(creates == before_creates + 1 && starts == before_starts + 1 && joins == before_joins);
    assert(atomic_load(&history_saves) == 1 && b->history_target == 4 && b->history_slot == 2);
    assert(b->history_job == HISTORY_RESTORE && !b->layered_work.back_requested);
    assert(!strcmp(b->history_source, "sdmc:/switch/nx2-brerun/history-source"));
    atomic_store(&hold, false);
    wait_for_completion(b);
    assert(b->dialog == DIALOG_SAVE_HISTORY && b->history_job == HISTORY_NO_ACTION);
    assert(!strcmp(b->history_message, "History save completed."));
    assert(!sleep_disabled && disables == before_disables + 1 && enables == before_enables + 1);

    b->history_job = HISTORY_NO_ACTION;
    b->history_target = 0;
    stall("/history-targets");
    const unsigned target_creates = creates, target_starts = starts;
    const unsigned target_disables = disables, target_enables = enables;
    start_layered_work(b, self, LAYERED_HISTORY_TARGETS);
    assert(b->dialog == DIALOG_LAYERED_WAIT && b->layered_work.active && b->layered_work.compact_progress);
    assert(b->layered_work.previous == DIALOG_SAVE_HISTORY && !b->layered_work.restore_sleep && !sleep_disabled);
    wait_for_read();
    start_layered_work(b, self, LAYERED_HISTORY_TARGETS);
    update_layered_work(b, self, HidNpadButton_B);
    assert(!b->layered_work.back_requested && creates == target_creates + 1 && starts == target_starts + 1);
    assert(atomic_load(&history_targets) == 1 && !sleep_disabled);
    atomic_store(&hold, false);
    wait_for_completion(b);
    assert(b->dialog == DIALOG_SAVE_HISTORY && b->history_target == 4);
    assert(!strcmp(b->history_message, "History targets ready."));
    assert(disables == target_disables && enables == target_enables);

    for (unsigned action = 0; action < 2; ++action) {
        for (unsigned fail = 0; fail < 2; ++fail) {
            b->dialog = DIALOG_SAVE_HISTORY;
            b->history_job = action ? HISTORY_NO_ACTION : HISTORY_RESTORE;
            const unsigned old_creates = creates, old_starts = starts, old_closes = closes;
            const unsigned old_disables = disables, old_enables = enables, old_joins = joins;
            fail_create = fail == 0;
            fail_start = fail == 1;
            start_layered_work(b, self, action ? LAYERED_HISTORY_TARGETS : LAYERED_HISTORY_SAVE);
            fail_create = fail_start = false;
            assert(!b->layered_work.active && b->dialog == DIALOG_SAVE_HISTORY);
            assert(b->history_job == HISTORY_NO_ACTION);
            assert(!strcmp(b->history_message, "Could not start the save task. Press A to retry."));
            assert(creates == old_creates + 1 && starts == old_starts + fail &&
                   closes == old_closes + fail && joins == old_joins);
            assert(disables == old_disables + (action ? 0u : fail) &&
                   enables == old_enables + (action ? 0u : fail) && !sleep_disabled);
        }
    }

    b->dialog = DIALOG_SAVE_HISTORY;
    b->history_job = HISTORY_RESTORE;
    stall("/history-save");
    const unsigned shutdown_joins = joins, shutdown_closes = closes;
    const unsigned shutdown_disables = disables, shutdown_enables = enables;
    start_layered_work(b, self, LAYERED_HISTORY_SAVE);
    wait_for_read();
    atomic_store(&joining, false);
    pthread_t release;
    assert(!pthread_create(&release, NULL, release_during_join, NULL));
    stop_fixture_work(b);
    assert(!pthread_join(release, NULL));
    assert(!b->layered_work.active && !b->layered_work.thread.created);
    assert(joins == shutdown_joins + 1 && closes == shutdown_closes + 1);
    assert(!sleep_disabled && disables == shutdown_disables + 1 && enables == shutdown_enables + 1);
    assert(b->dialog == DIALOG_LAYERED_WAIT && !strcmp(b->history_message, "History save completed."));
}

static void check_return_sleep(Browser *b, const char *self) {
    const LayeredAction actions[] = {LAYERED_RESTORE, LAYERED_RESTORE, LAYERED_RETURN_FILES, LAYERED_RETURN_SNAPSHOT};
    for (unsigned i = 0; i < sizeof actions / sizeof *actions; ++i) {
        return_pending = i == 1;
        const bool keep_awake = i != 0;
        const unsigned before_disables = disables, before_enables = enables;
        start_layered_work(b, self, actions[i]);
        assert(b->layered_work.active && b->layered_work.restore_sleep == keep_awake && sleep_disabled == keep_awake);
        join_layered_work(&b->layered_work);
        assert(!sleep_disabled && disables == before_disables + keep_awake && enables == before_enables + keep_awake);
    }
    for (unsigned fail = 0; fail < 2; ++fail) {
        b->dialog = DIALOG_RETURN_SNAPSHOT;
        b->return_snapshot_message[0] = 0;
        const unsigned before_disables = disables, before_enables = enables;
        fail_create = fail == 0;
        fail_start = fail == 1;
        start_layered_work(b, self, LAYERED_RETURN_SNAPSHOT);
        fail_create = fail_start = false;
        assert(!b->layered_work.active && !sleep_disabled);
        assert(b->dialog == DIALOG_RETURN_SNAPSHOT && strstr(b->return_snapshot_message, "retry"));
        assert(disables == before_disables + fail && enables == before_enables + fail);
    }
}

static bool backup_dialog(Browser *b, const char *self, u64 keys) {
#include "backup_button.inc"
    return false;
}
static void exercise_direct_backup(void) {
    Browser b = {0};
    const char *self = "sdmc:/test.nro";
    b.options_game.title_id = 99;
    b.dialog = DIALOG_SAVE_BACKUP;
    for (unsigned i = 0; i < 2; ++i) {
        b.backup_queued = true;
        fail_create = i == 0;
        fail_start = i == 1;
        assert(backup_dialog(&b, self, 0));
        assert(!b.layered_work.active && !b.backup_queued && b.dialog == DIALOG_SAVE_BACKUP &&
               b.backup_result == IZ_SAVE_BACKUP_ERROR && !sleep_disabled);
        fail_create = fail_start = false;
    }
    const IzSaveBackupResult outcomes[] = {IZ_SAVE_BACKUP_DONE, IZ_SAVE_BACKUP_EMPTY,
                                          IZ_SAVE_BACKUP_ERROR, IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED};
    for (unsigned i = 0; i < sizeof outcomes / sizeof *outcomes; ++i) {
        b.backup_queued = true;
        next_backup = outcomes[i];
        atomic_store(&blocked, false);
        atomic_store(&hold, true);
        assert(backup_dialog(&b, self, 0) && !b.backup_queued && b.dialog == DIALOG_LAYERED_WAIT);
        wait_for_read();
        assert(sleep_disabled && b.layered_work.active && backup_runs == i + 1);
        update_layered_work(&b, self, HidNpadButton_A | HidNpadButton_B);
        assert(b.dialog == DIALOG_LAYERED_WAIT && b.layered_work.active);
        atomic_store(&hold, false);
        wait_for_completion(&b);
        assert(!sleep_disabled && b.dialog == DIALOG_SAVE_BACKUP && b.backup_result == outcomes[i]);
    }
    b.direct_backups.mode = IZ_DIRECT_LIST;
    b.backup_queued = true;
    assert(backup_dialog(&b, self, 0));
    wait_for_completion(&b);
    assert(backup_dialog(&b, self, grid_down) && b.direct_backups.selected == 1);
    assert(backup_dialog(&b, self, HidNpadButton_A) && b.backup_queued);
    assert(backup_dialog(&b, self, 0));
    wait_for_completion(&b);
    assert(b.direct_backups.mode == IZ_DIRECT_RESTORE && b.backup_result == IZ_SAVE_BACKUP_DONE);
    assert(backup_dialog(&b, self, HidNpadButton_B) && b.dialog == DIALOG_OPTIONS && !b.direct_backups.items);
    b.dialog=DIALOG_SAVE_BACKUP; b.direct_cursor=1;
    b.direct_backups.mode=IZ_DIRECT_DUPLICATE; b.backup_queued=true; b.recovery_retry=true;
    assert(backup_dialog(&b,self,0)); wait_for_completion(&b);
    assert(b.backup_result==IZ_SAVE_BACKUP_ERROR && !b.direct_backups.target);
    b.recovery_retry=false; b.backup_queued=true;
    assert(backup_dialog(&b,self,0)); wait_for_completion(&b);
    assert(b.backup_result==IZ_SAVE_BACKUP_DONE && b.direct_backups.target==3);
    assert(backup_dialog(&b,self,HidNpadButton_B) && b.direct_cursor==3 &&
           b.dialog==DIALOG_DIRECT_SLOT && b.switch_saves_loading);
    atomic_store(&blocked, false);
}
static void exercise_recheck(void) {
    Browser b = {0};
    b.layered.external.title = 1;
    b.layered_parent = DIALOG_EXTERNAL_GAMES;
    strcpy(b.layered.external_endpoint, "192.168.1.3:28380");
    strcpy(b.layered.folder, "sdmc:/generation");
    checking_test = true;
    const char *app = "sdmc:/test.nro";
    reject_network = true;
    start_layered_work(&b, app, LAYERED_EXTERNAL_CHECK);
    assert(!b.layered_work.active && !owns_network && !staged);
    reject_network = false;
    for (unsigned i = 0; i < 2; ++i) {
        fail_create = i == 0; fail_start = i == 1;
        start_layered_work(&b, app, LAYERED_EXTERNAL_CHECK);
        assert(!b.layered_work.active && !owns_network && owners == releases);
        fail_create = fail_start = false;
    }
    atomic_store(&blocked,false); atomic_store(&hold,true);
    start_layered_work(&b, app, LAYERED_EXTERNAL_CHECK);
    wait_for_read(); assert(owns_network);
    update_layered_work(&b, app, HidNpadButton_B);
    wait_for_completion(&b);
    assert(!staged && !owns_network && b.dialog == b.layered_parent);
    atomic_store(&hold,false);
    check_error=ESTALE;
    start_layered_work(&b, app, LAYERED_EXTERNAL_CHECK); wait_for_completion(&b);
    assert(!staged && !owns_network && owners == releases);
    check_error=0;
    for (unsigned i=0;i<2;++i) {
        if (i) b.layered.external_endpoint[0]=0;
        start_layered_work(&b, app, LAYERED_EXTERNAL_CHECK); wait_for_completion(&b);
        assert(staged == i+1 && !owns_network && owners == releases);
    }
    // A Back event delivered on the same frame as a completed check still cancels.
    start_layered_work(&b, app, LAYERED_EXTERNAL_CHECK);
    while (!atomic_load(&b.layered_work.finished)) poll_pause();
    update_layered_work(&b,app,HidNpadButton_B);
    assert(!b.layered_work.active && staged==2);
    check_error = ENOTRECOVERABLE;
    start_layered_work(&b, app, LAYERED_EXTERNAL_CHECK);
    wait_for_completion(&b);
    assert(staged == 2 && !strcmp(b.layered.message, IZ_EXTERNAL_USB_RESTART));
    b.layered.preview.small = 1;
    check_error = ESTALE;
    confirm_donor_resize(&b, app);
    wait_for_completion(&b);
    assert(!resized && staged == 2);
    check_error = 0;
    confirm_donor_resize(&b, app);
    wait_for_completion(&b);
    assert(resized == 1 && staged == 3 && !b.layered.preview.small);
    checking_test = false;
    atomic_store(&blocked,false);
}
static void check_usb_return(const char *self) {
    Browser fixture = {.dialog = DIALOG_LAYERED};
    Browser *b = &fixture;
    IzLayeredSession *l = &b->layered;
    l->id = l->home_revision.program = UINT64_C(0x0100000000004000);
    assert(iz_title_data_path(self, l->id, "nsz-", "-layeredfs", true, l->data, sizeof l->data));
    const char *packs[] = {"Frost", "Pixel", "ZetaHD", "Zeta"};
    for (unsigned i = 0; i < 4; ++i) {
        const bool more = i == 1, home = i == 2, archives = i != 3;
        l->home_catalog = home;
        l->screen = home ? IZ_LFS_HOME_PACKS : IZ_LFS_MODSETS;
        l->history_count = l->cursor = 0;
        if (home) assert(refresh_home_packs(l, self));
        else { assert(iz_modsets_edit(l->data)); l->mods_loaded = true; }
        if (more) assert(update_layered(b,self,HidNpadButton_Y) && l->screen == IZ_LFS_MODS_MENU);
        if (archives) {
            open_mod_inbox(b,self);
            wait_for_completion(b);
            assert(l->screen == IZ_LFS_MODZIP && update_layered(b,self,HidNpadButton_Y));
        } else {
            l->cursor = iz_modsets_count() + 1;
            assert(update_layered(b,self,HidNpadButton_A));
        }
        assert(poll_import_dialog(b,self,HidNpadButton_A) && b->dialog == DIALOG_EXTERNAL_GAMES);
        // Use the same on-card import as the USB worker, then the real browser return path.
        char pending[512], ready[512];
        snprintf(b->external.mod_focus, sizeof b->external.mod_focus, "%s.zip", packs[i]);
        snprintf(pending,sizeof pending,"%s/downloads/%.95s.ready",l->data,b->external.mod_focus);
        snprintf(ready,sizeof ready,"%s/downloads/%.95s",l->data,b->external.mod_focus);
        assert(!rename(pending,ready));
        assert(iz_modarchive_auto(l->data,b->external.mod_focus,l->id,true,NULL,NULL,NULL,l->message,sizeof l->message)==1);
        stall(archives ? "/downloads" : "/mods");
        b->dialog = DIALOG_LAYERED;
        b->external.mod_return = b->external.mod_changed = true;
#include "usb_return.inc"
        assert(b->dialog == DIALOG_LAYERED_WAIT && !b->external.mod_return);
        wait_for_read();
        if (i) assert(update_layered_work(b,self,HidNpadButton_B));
        atomic_store(&hold,false);
        wait_for_completion(b);
        blocked_leaf = NULL;
        if (!i) {
            assert(l->screen == IZ_LFS_MODZIP && !strcmp(iz_modarchive_name(l->cursor),b->external.mod_focus));
            assert(update_layered(b,self,HidNpadButton_B));
        }
        if (more) {
            assert(l->screen == IZ_LFS_MODS_MENU && l->mod_focus >= 0 && l->mod_focus < iz_modsets_count());
            assert(!strcmp(iz_modset_name(l->mod_focus),packs[i]));
            assert(update_layered(b,self,HidNpadButton_B));
        }
        if (home) {
            assert(l->screen == IZ_LFS_HOME_PACKS && iz_home_packs_count()==4);
            const IzHomePackRow pack = iz_home_pack_at(l->cursor);
            assert(pack.data && !strcmp(pack.data,l->data) && !strcmp(pack.name,packs[i]));
        } else {
            assert(l->screen == IZ_LFS_MODSETS && iz_modsets_count()==(int)i+2);
            assert(l->cursor >= 0 && l->cursor < iz_modsets_count());
            assert(!strcmp(iz_modset_name(l->cursor),packs[i]) && !iz_modset_selected(l->cursor));
        }
    }
    // A failed refresh must still report the read error after an early Back.
    open_mod_inbox(b,self);
    wait_for_completion(b);
    assert(l->screen == IZ_LFS_MODZIP);
    unreadable_item = "/mods/Frost";
    stall("/downloads");
    start_layered_work(b,self,LAYERED_MOD_REFRESH);
    wait_for_read();
    assert(update_layered_work(b,self,HidNpadButton_B));
    atomic_store(&hold,false);
    wait_for_completion(b);
    unreadable_item = blocked_leaf = NULL;
    assert(l->screen == IZ_LFS_MESSAGE && strstr(l->message,"refresh"));
    assert(update_layered(b,self,HidNpadButton_B) && l->screen == IZ_LFS_MODSETS);
    assert(!l->mods_loaded && update_layered(b,self,HidNpadButton_X));
    wait_for_completion(b);
    assert(l->mods_loaded && iz_modsets_count()==5);
    puts("USB mod refresh: archives, More, HOME packs, immediate Back, exact focus and retry passed.");
}

int main(void) {
    Browser b = {0};
    IzLayeredSession *l = &b.layered;
    controller = pthread_self();
    exercise_recheck();
    exercise_direct_backup();
    const char *self = "sdmc:/switch/nx2-brerun/nx2-brerun.nro";

    l->id = UINT64_C(0x0100000000001000);
    assert(iz_title_data_path(self, l->id, "nsz-", "-layeredfs", true, l->data, sizeof l->data));
    l->screen = IZ_LFS_MODS_MENU;
    l->cursor = IZ_MODS_SETS;
    l->nsz = true;
    l->settings_only = true;
    l->profile_slot = 3;
    l->screen = IZ_LFS_SETTINGS; l->cursor = IZ_LAYERED_MODS_ROW;
    request_list(&b, self, HidNpadButton_A);
    assert(b.layered_work.active);
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODSETS && !l->cursor && l->mods_loaded && l->history_count == 1);
    assert(iz_layered_back(l) && l->screen == IZ_LFS_SETTINGS && l->cursor == IZ_LAYERED_MODS_ROW);
    l->screen = IZ_LFS_MODS_MENU; l->cursor = 0;
    assert(update_layered(&b, self, HidNpadButton_Right) && l->cursor == 0);
    assert(update_layered(&b, self, grid_down) && l->cursor == 1);
    assert(update_layered(&b, self, grid_up) && l->cursor == 0);
    l->cursor = IZ_MODS_PROFILES;
    char other_game[512];
    assert(iz_title_data_path(self, l->id + 0x2000, "nsz-", "-layeredfs", true, other_game, sizeof other_game));
    assert(iz_modsets_edit(other_game) && !iz_modsets_count());
    // Opening profiles directly must switch the editor away from the previous game.
    assert(update_layered(&b, self, HidNpadButton_A));
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODPROFILES && iz_modprofiles_count() == 1);
    assert(!strcmp(iz_modprofile_name(0), "Default") && iz_modsets_count() == 2);
    assert(iz_layered_back(l) && l->screen == IZ_LFS_MODS_MENU);
    l->cursor = IZ_MODS_SETS;

    stall("/mods");
    assert(update_layered(&b, self, HidNpadButton_A));
    assert(b.dialog == DIALOG_LAYERED_WAIT && b.layered_work.compact_progress);
    wait_for_read();
    assert(update_layered_work(&b, self, HidNpadButton_B) && b.layered_work.back_requested);
    assert(b.layered_work.active && l->screen == IZ_LFS_MODS_MENU);
    atomic_store(&hold, false);
    wait_for_completion(&b);
    assert(b.dialog == DIALOG_LAYERED && l->screen == IZ_LFS_MODS_MENU);
    assert(l->cursor == IZ_MODS_SETS && !l->history_count);

    assert(update_layered(&b, self, HidNpadButton_A));
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODSETS && iz_modsets_count() == 2 && iz_modsets_edit_binding() == 3);
    assert(!strcmp(iz_modset_name(0), "Translation") && iz_modset_selected(0));
    assert(iz_layered_back(l));
    unreadable_item = "/mods/Textures";
    assert(update_layered(&b, self, HidNpadButton_A));
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MESSAGE && strstr(l->message, "Could not read the mod folders"));
    assert(iz_modsets_count() == 2 && iz_modset_selected(0) && !iz_modset_missing(1));
    unreadable_item = NULL;
    assert(iz_layered_back(l));
    assert(update_layered(&b, self, HidNpadButton_A));
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODSETS);

    // A stages local changes; More and Back persist them before leaving the cards.
    l->cursor = 0;
    assert(update_layered(&b, self, HidNpadButton_A) && iz_modsets_dirty() && !iz_modset_selected(0));
    assert(update_layered(&b, self, HidNpadButton_Y) && l->screen == IZ_LFS_MODS_MENU && !iz_modsets_dirty());
    assert(update_layered(&b, self, HidNpadButton_B) && l->screen == IZ_LFS_MODSETS && l->cursor == 0);
    assert(update_layered(&b, self, HidNpadButton_A) && iz_modsets_dirty() && iz_modset_selected(0));
    char invalid_tmp[512];
    assert(snprintf(invalid_tmp, sizeof invalid_tmp, "%s/profiles/selection.txt.tmp", l->data) < (int)sizeof invalid_tmp);
    assert(!mkdir(invalid_tmp, 0777));
    assert(update_layered(&b, self, HidNpadButton_B) && l->screen == IZ_LFS_MESSAGE && iz_modsets_dirty());
    assert(update_layered(&b, self, HidNpadButton_B) && l->screen == IZ_LFS_MODSETS && l->cursor == 0);
    assert(!rmdir(invalid_tmp));
    assert(update_layered(&b, self, HidNpadButton_B) && l->screen == IZ_LFS_MODS_MENU && !iz_modsets_dirty());
    assert(update_layered(&b, self, HidNpadButton_A));
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODSETS && iz_modset_selected(0));
    // The automatic source toggles in place and cannot be reordered as a local pack.
    l->cursor = iz_modsets_count();
    assert(update_layered(&b, self, HidNpadButton_L) && l->cursor == iz_modsets_count());
    const unsigned source_history = l->history_count;
    assert(update_layered(&b, self, HidNpadButton_A)); wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODSETS && !l->atmosphere.enabled && l->history_count == source_history);
    assert(update_layered(&b, self, HidNpadButton_A)); wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODSETS && l->atmosphere.enabled);
    l->cursor = 0;

    // Both entry points preserve their previous screen and pick USB or network.
    l->cursor = iz_modsets_count()+1;
    assert(update_layered(&b,self,HidNpadButton_A) && l->screen==IZ_LFS_MOD_UPLOAD && l->cursor==0);
    assert(update_layered(&b,self,grid_down) && l->cursor==1);
    assert(update_layered(&b,self,HidNpadButton_A) && b.mod_transfer_requested && l->screen==IZ_LFS_MODSETS);
    b.mod_transfer_requested=false;
    open_mod_inbox(&b,self);wait_for_completion(&b);assert(l->screen==IZ_LFS_MODZIP);
    assert(update_layered(&b,self,HidNpadButton_Y) && l->screen==IZ_LFS_MOD_UPLOAD);
    assert(poll_import_dialog(&b,self,HidNpadButton_A) && b.dialog==DIALOG_EXTERNAL_GAMES && !b.mod_usb_requested);
    b.dialog=DIALOG_LAYERED;
    assert(update_layered(&b,self,HidNpadButton_B) && l->screen==IZ_LFS_MODZIP);
    assert(update_layered(&b,self,HidNpadButton_B) && l->screen==IZ_LFS_MODSETS);
    l->cursor=0;

    // Atmosphere discovery runs off the input thread. Back cancels opening the page.
    blocked_stat = "/atmosphere.cfg";
    atomic_store(&blocked, false);
    atomic_store(&hold, true);
    assert(update_layered(&b, self, HidNpadButton_Plus));
    assert(!launcher_requests_exit(&b, HidNpadButton_Plus));
    wait_for_read();
    assert(update_layered_work(&b, self, HidNpadButton_B));
    atomic_store(&hold, false);
    wait_for_completion(&b);
    blocked_stat = NULL;
    assert(l->screen == IZ_LFS_MODSETS);
    assert(update_layered(&b, self, HidNpadButton_Plus));
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_ATMOSPHERE && l->atmosphere.enabled);
    const unsigned atmosphere_history = l->history_count;
    assert(update_layered(&b, self, HidNpadButton_A));
    wait_for_completion(&b);
    assert(!l->atmosphere.enabled && !l->atmosphere.message[0]);
    assert(update_layered(&b, self, HidNpadButton_X));
    wait_for_completion(&b);
    assert(!l->atmosphere.enabled && l->history_count == atmosphere_history);
    unreadable_item = "/atmosphere.cfg";
    assert(update_layered(&b, self, HidNpadButton_X));
    wait_for_completion(&b);
    assert(l->atmosphere.message[0] && l->screen == IZ_LFS_ATMOSPHERE);
    assert(update_layered(&b, self, HidNpadButton_A));
    wait_for_completion(&b);
    assert(strstr(l->atmosphere.message, "Could not save"));
    unreadable_item = NULL;
    assert(update_layered(&b, self, HidNpadButton_X));
    wait_for_completion(&b);
    assert(!l->atmosphere.enabled && !l->atmosphere.message[0]);
    assert(l->history_count == atmosphere_history);
    assert(update_layered(&b, self, HidNpadButton_B));
    assert(l->screen == IZ_LFS_MODSETS);

    stall("/profiles/presets");
    assert(request_profiles(&b, self, HidNpadButton_ZL));
    assert(b.dialog == DIALOG_LAYERED_WAIT);
    wait_for_read();
    update_layered_work(&b, self, 0);
    assert(b.layered_work.active);
    atomic_store(&hold, false);
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODPROFILES && l->edit_profile_slot == 3);
    assert(iz_modprofiles_count() == 1 && iz_modprofile_slot(0) == 3);
    assert(iz_layered_back(l));

    // An external FTP upload becomes visible only once it is complete. Opening
    // Mods installs it on the worker, retaining the existing selection and slot.
    char pending_zip[1024], ready_zip[1024];
    snprintf(pending_zip,sizeof pending_zip,"%s/downloads/NewPack.zip.ready",l->data);
    snprintf(ready_zip,sizeof ready_zip,"%s/downloads/NewPack.zip",l->data);
    assert(!rename(pending_zip,ready_zip));
    stall("/downloads");
    start_layered_work(&b,self,LAYERED_MOD_SETS);
    assert(sleep_disabled);wait_for_read();
    atomic_store(&hold,false);wait_for_completion(&b);
    assert(!sleep_disabled && l->screen==IZ_LFS_MODSETS && iz_modsets_count()==3);
    assert(!strcmp(iz_modset_name(1),"NewPack") && !iz_modset_selected(1));
    assert(iz_modset_selected(0) && iz_modsets_edit_binding()==3);
    stall("/downloads");
    open_mod_inbox(&b, self);
    assert(b.dialog == DIALOG_LAYERED_WAIT);
    wait_for_read();
    atomic_store(&hold, false);
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODZIP && iz_modarchives_count() == 1);

    strcpy(l->mod_zip, iz_modarchive_name(0));
    assert(iz_modarchive_inspect(l->data, l->mod_zip, l->id, &l->mod_archive, l->message, sizeof l->message));
    iz_layered_show(l, IZ_LFS_MODZIP_CONFIRM);
    stall("/mods");
    start_layered_work(&b, self, LAYERED_MOD_INSTALL);
    assert(sleep_disabled);
    wait_for_read();
    atomic_store(&hold, false);
    wait_for_completion(&b);
    assert(!sleep_disabled && l->screen == IZ_LFS_MESSAGE && strstr(l->message, "pack was installed"));
    assert(iz_modsets_count() == 3 && !strcmp(iz_modset_name(1), "NewPack") && !iz_modset_selected(1));
    assert(iz_layered_back(l) && l->screen == IZ_LFS_MODSETS);
    // A real local deletion is reviewed first, B cancels, and A uses the worker.
    l->cursor = 1; iz_modset_toggle(1); assert(iz_modsets_save() && iz_modset_selected(1));
    assert(update_layered(&b,self,HidNpadButton_Y) && l->screen==IZ_LFS_MODS_MENU);
    l->cursor=IZ_MODS_DELETE;
    assert(update_layered(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(l->screen==IZ_LFS_MOD_DELETE && !strcmp(l->mod_removal.name,"NewPack"));
    assert(update_layered(&b,self,HidNpadButton_B) && l->screen==IZ_LFS_MODS_MENU);
    assert(iz_modsets_count()==3 && iz_modset_selected(1));
    assert(update_layered(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(update_layered(&b,self,HidNpadButton_A) && sleep_disabled);wait_for_completion(&b);
    assert(!sleep_disabled && l->screen==IZ_LFS_MESSAGE && strstr(l->message,"mod was deleted"));
    assert(iz_modsets_count()==2 && iz_modset_selected(0) && iz_modsets_edit_binding()==3);
    assert(iz_modprofiles_list() && iz_modprofiles_count()==1);
    assert(update_layered(&b,self,HidNpadButton_B) && l->screen==IZ_LFS_MODSETS);
    open_mod_inbox(&b,self);wait_for_completion(&b);assert(iz_modarchives_count()==1);
    assert(update_layered(&b,self,HidNpadButton_X));wait_for_completion(&b);
    assert(l->screen==IZ_LFS_MOD_DELETE && l->mod_removal.archive);
    assert(update_layered(&b,self,HidNpadButton_B) && l->screen==IZ_LFS_MODZIP && iz_modarchives_count()==1);
    assert(update_layered(&b,self,HidNpadButton_X));wait_for_completion(&b);
    assert(update_layered(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(l->screen==IZ_LFS_MESSAGE && strstr(l->message,"archive was deleted") && iz_modarchives_count()==0);
    assert(iz_modsets_count()==2);
    check_import_work(&b, self);
    check_history_work(&b, self);
    check_return_sleep(&b, self);
    // Update metadata and preference changes use the same worker, with their own return route.
    b.dialog = b.content_return = DIALOG_OPTIONS;
    b.options_game.title_id=UINT64_C(0x0100000000001000);
    strcpy(b.options_game.name,"Games/test.nsp");
    strcpy(b.switch_update_source, "sdmc:/Games/test.nsp");
    FILE *dlc=fopen("sdmc:/Games/Sample [DLC Gold] [0100000000002001][v0].nsp","wb");
    assert(dlc && !fclose(dlc));
    char report_dir[704], last_dlc[160];
    assert(iz_game_data_path(self,b.options_game.title_id,report_dir,sizeof report_dir));
    BrAddonRun last_run;
    br_addon_begin(&last_run,b.options_game.title_id,report_dir+5);
    br_addon_built(&last_run,UINT64_C(0x0100000000002001),4,2);
    last_run.report.state=BR_ADDON_READY;
    br_addon_finish(&last_run);
    blocked_stat = ".update.cfg"; atomic_store(&blocked,false); atomic_store(&hold,true);
    start_layered_work(&b,self,LAYERED_UPDATE_READ);
    wait_for_read();
    assert(update_layered_work(&b,self,HidNpadButton_B));
    atomic_store(&hold,false);wait_for_completion(&b);blocked_stat=NULL;
    assert(b.dialog == DIALOG_OPTIONS);
    start_layered_work(&b,self,LAYERED_UPDATE_READ);wait_for_completion(&b);
    assert(b.dialog == DIALOG_SWITCH_CONTENT && b.switch_update_enabled && b.switch_update_toggle);
    assert(b.switch_update_bytes == 64 && b.switch_update_version == 65536);
    assert(!strcmp(b.switch_update_display_version, "1.3.0") && !b.switch_update_imported);
    update_cache_ready=true;
    assert(update_content(&b,self,HidNpadButton_X));wait_for_completion(&b);
    assert(b.switch_update_imported);
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(!b.switch_update_enabled && b.transfer_refresh);
    assert(!strcmp(b.switch_update_display_version, "1.3.0") && !b.switch_update_imported);
    char update_source[512]; uint64_t update_bytes;
    assert(!iz_switch1_update_file(b.switch_update_source, update_source, &update_bytes, NULL));
    assert(iz_switch1_update_available(b.switch_update_source, update_source, &update_bytes, NULL) && update_bytes == 64);
    assert(update_content(&b,self,HidNpadButton_X));wait_for_completion(&b);
    assert(!b.switch_update_enabled);
    assert(content_menu.list.count==1 && content_menu.direct && !content_menu.unlocked);
    assert(update_content(&b,self,grid_down) && content_menu.cursor==1 && !content_can_change());
    assert(update_content(&b,self,HidNpadButton_A) && b.dialog==DIALOG_SWITCH_CONTENT && content_menu.list.rows[0].enabled);
    assert(update_content(&b,self,grid_down) && content_menu.cursor==2 && !content_can_change());
    assert(update_content(&b,self,grid_up) && update_content(&b,self,grid_up));
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(content_menu.unlocked && b.switch_update_enabled && content_menu.list.rows[0].enabled);
    assert(update_content(&b,self,grid_down) && content_can_change());
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(!content_menu.list.rows[0].enabled && content_menu.cursor==1);
    assert(update_content(&b,self,grid_down) && content_menu.direct_on);
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(!content_menu.direct_on && content_menu.cursor==2);
    // Toggling both the package and the global Direct preference cannot
    // rewrite what the previous Direct launch actually applied.
    br_addon_message(&content_menu.last_direct,content_menu.list.game,
                     content_menu.list.rows[0].id,last_dlc,sizeof last_dlc);
    assert(strstr(last_dlc,"aoc/0001") && strstr(last_dlc,"4 replaced, 2 added"));
    assert(update_content(&b,self,grid_up) && update_content(&b,self,grid_up));
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(!content_menu.unlocked && !content_menu.list.rows[0].enabled && !content_menu.direct_on);
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(content_menu.unlocked && !content_menu.list.rows[0].enabled && !content_menu.direct_on);
    FILE *second=fopen("sdmc:/Games/test.nsp.update.nsz","wb");
    assert(second && fputs("PFS0",second)>=0 && !fclose(second));
    assert(update_content(&b,self,HidNpadButton_X));wait_for_completion(&b);
    assert(content_menu.patches.count==1 && content_menu.copies[0]==2 && !content_can_choose());
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(!content_menu.files.active && !content_menu.unlocked && !content_menu.files.rows[1].enabled);
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(content_menu.files.active==1 && content_menu.unlocked);
    different_revision=true;
    assert(update_content(&b,self,HidNpadButton_X));wait_for_completion(&b);
    assert(content_menu.patches.count==2 && content_menu.patches.active==1 && content_can_choose());
    assert(update_content(&b,self,grid_down) && update_content(&b,self,HidNpadButton_Y));wait_for_completion(&b);
    assert(content_menu.patches.active==2 && !content_menu.patches.rows[0].enabled && content_menu.unlocked);
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(!content_menu.patches.active && !content_menu.unlocked);
    assert(update_content(&b,self,grid_up) && update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(content_menu.patches.active==1 && !content_menu.patches.rows[1].enabled && content_menu.unlocked);
    update_version_missing=true;
    assert(update_content(&b,self,HidNpadButton_X));wait_for_completion(&b);
    assert(!b.switch_update_display_version[0] && b.switch_update_version==65536);
    update_metadata_failure=true;
    assert(update_content(&b,self,HidNpadButton_X));wait_for_completion(&b);
    assert(!b.switch_update_display_version[0] && !b.switch_update_version && b.switch_update_error[0]);
    assert(!content_can_remove());
    update_metadata_failure=false;
    different_revision=false;
    const char *base="sdmc:/Games/test.nsp",*nsp="sdmc:/Games/test.nsp.update.nsp",
               *nsz="sdmc:/Games/test.nsp.update.nsz",
               *addon="sdmc:/Games/Sample [DLC Gold] [0100000000002001][v0].nsp";
    const unsigned char valid[64]={'P','F','S','0',1,0,0,0,4,[40]='a'};
    const char *packages[]={nsp,nsz,addon};
    for (unsigned j=0;j<3;++j) {
        FILE *f=fopen(packages[j],"wb");
        assert(f && fwrite(valid,1,64,f)==64 && !fclose(f));
    }
    assert(update_content(&b,self,HidNpadButton_X));wait_for_completion(&b);
    assert(content_menu.copies[0]==2 && content_menu.patches.active==1 && content_can_remove());
    assert(update_content(&b,self,grid_down) && content_menu.manage && !content_menu.cursor);
    assert(update_content(&b,self,grid_down) && !content_menu.manage && content_menu.cursor==1);
    assert(update_content(&b,self,grid_up) && content_menu.manage && !content_menu.cursor);
    assert(update_content(&b,self,grid_up) && !content_menu.manage && !content_menu.cursor);
    assert(update_content(&b,self,grid_down) && content_menu.manage);
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(content_menu.action==CONTENT_CONFIRM && !strcmp(content_menu.removal.path,nsz));
    assert(update_content(&b,self,HidNpadButton_L));wait_for_completion(&b);
    assert(content_menu.action==CONTENT_CONFIRM && !strcmp(content_menu.removal.path,nsp));
    assert(update_content(&b,self,HidNpadButton_A|HidNpadButton_B));
    assert(content_menu.action==CONTENT_EDIT && !access(nsp,F_OK));
    assert(update_content(&b,self,HidNpadButton_Minus));wait_for_completion(&b);
    FILE *f=fopen(nsz,"ab"); assert(f && fputc('x',f)!=EOF && !fclose(f));
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(content_menu.error[0] && !access(nsp,F_OK) && !access(nsz,F_OK));
    assert(update_content(&b,self,HidNpadButton_Minus));wait_for_completion(&b);
    recovery_pending=true;
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(content_menu.error[0] && !access(nsz,F_OK));
    recovery_pending=false;
    assert(content_menu.manage && update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(content_menu.action==CONTENT_CONFIRM && !strcmp(content_menu.removal.path,nsz));
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(access(nsz,F_OK) && !access(nsp,F_OK) && !access(base,F_OK));
    assert(content_menu.patches.count==1 && content_menu.copies[0]==1 && content_menu.unlocked && !content_menu.manage);
    assert(update_content(&b,self,grid_down) && update_content(&b,self,HidNpadButton_Minus));wait_for_completion(&b);
    assert(content_menu.action==CONTENT_CONFIRM && !strcmp(content_menu.removal.path,addon));
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(access(addon,F_OK) && !access(nsp,F_OK) && !access(base,F_OK) && !content_menu.list.count);
    // Mixed split suffixes are removed only as a complete, verified family.
    const char *a="sdmc:/Games/test.nsp.update.nsp.00",*z="sdmc:/Games/test.nsp.update.nsp.001";
    assert(!unlink(nsp));
    f=fopen(a,"wb"); assert(f && fwrite(valid,1,32,f)==32 && !fclose(f));
    f=fopen(z,"wb"); assert(f && fwrite(valid+32,1,32,f)==32 && !fclose(f));
    assert(update_content(&b,self,HidNpadButton_X));wait_for_completion(&b);
    content_menu.cursor=0;
    assert(update_content(&b,self,HidNpadButton_Minus));wait_for_completion(&b);
    assert(content_menu.action==CONTENT_CONFIRM && content_menu.removal.parts==2);
    assert(update_content(&b,self,HidNpadButton_A));wait_for_completion(&b);
    assert(!content_menu.patches.count && !content_can_remove() && !access(base,F_OK) && access(a,F_OK) && access(z,F_OK));
    assert(!package_path_safe("sdmc:/Games/../other.nsp") && !package_path_safe("usb:/test.nsp"));
    puts("Removal: grouped copies, cancel, changed files, pending recovery, DLC, mixed parts and base protection passed.");
    assert(update_content(&b,self,HidNpadButton_B));
    assert(b.dialog == DIALOG_OPTIONS);
    check_usb_return(self);

}
