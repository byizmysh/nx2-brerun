#include "layered/return_snapshot.h"
#include "layered/session.h"
#include "library_cache.h"
#include "settings.h"

#include <assert.h>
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
typedef enum { DIALOG_LAYERED, DIALOG_LAYERED_WAIT } Dialog;
typedef struct { pthread_t id; void (*run)(void *); void *context; } Thread;

#include "types.inc"

typedef struct {
    LayeredWork layered_work;
    IzLayeredSession layered;
    IzReturnSnapshot return_snapshot;
    char return_snapshot_message[128];
    bool settings_error;
    struct { bool progress_screens; } original_global_settings;
    Dialog dialog, layered_parent;
} Browser;

enum { HidNpadButton_A = 1, HidNpadButton_B = 2, HidNpadButton_ZL = 4 };
#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_FAILED(rc) ((rc) != 0)

static pthread_t controller;
static atomic_bool blocked, hold;
static const char *blocked_leaf, *unreadable_item;
static bool sleep_disabled;

static void poll_pause(void) {
    nanosleep(&(const struct timespec){.tv_nsec = 1000000}, NULL);
}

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
    return (uint64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}
static uint64_t armTicksToNs(uint64_t ticks) { return ticks; }
static void mutexInit(Mutex *mutex) { (void)mutex; }
static void mutexLock(Mutex *mutex) { (void)mutex; }
static void mutexUnlock(Mutex *mutex) { (void)mutex; }
static void appletSetAutoSleepDisabled(bool off) { sleep_disabled = off; }

static Result threadCreate(Thread *t, void (*run)(void *), void *context,
                           void *stack, size_t size, int priority, int core) {
    (void)stack; (void)size; (void)priority; (void)core;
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
    return pthread_create(&t->id, NULL, launch, t);
}
static void threadWaitForExit(Thread *t) { assert(!pthread_join(t->id, NULL)); }
static void threadClose(Thread *t) { (void)t; }

static bool layered_donor_progress(LayeredAction action) { (void)action; return false; }
void lfs_hooks(void *work, void (*line)(void *, const char *), void (*file)(void *, const char *)) {
    assert(!work && !line && !file);
}
static IzLibraryFocus capture_launch_focus(Browser *b, const char *path) {
    (void)b; (void)path;
    assert(false);
    return (IzLibraryFocus){0};
}
static void recovery_interrupted(Browser *b, const char *self, const char *note) {
    (void)b; (void)self; (void)note;
    assert(false);
}
static void notice(Browser *b, const char *note) { (void)b; (void)note; assert(false); }
static void layered_back(Browser *b) { assert(iz_layered_back(&b->layered)); }
static bool refresh_home_packs(IzLayeredSession *l, const char *self) { (void)l; (void)self; assert(false); return false; }
static void layered_progress_file(void *work, const char *path) { (void)work; (void)path; }

#include "pages.inc"
#include "actions.inc"

static void run_layered_work(void *argument) {
    Browser *b = argument;
    LayeredWork *work = &b->layered_work;
    IzLayeredSession *l = &b->layered;
    switch (work->action) {
#include "reads.inc"
#include "install.inc"
        default: assert(false);
    }
#include "complete_worker.inc"
}

#include "schedule.inc"

static bool finish_work(Browser *b, u64 keys) {
    LayeredWork *work = &b->layered_work;
    IzLayeredSession *l = &b->layered;
#include "poll.inc"
    switch (work->action) {
#include "show_lists.inc"
#include "show_install.inc"
        default: assert(false);
    }
    return true;
}

static void request_list(Browser *b, const char *self, u64 keys) {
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

static void wait_for_read(void) {
    for (unsigned i = 0; i < 3000 && !atomic_load(&blocked); ++i) poll_pause();
    assert(atomic_load(&blocked));
}

static void wait_for_completion(Browser *b) {
    for (unsigned i = 0; i < 3000; ++i) {
        finish_work(b, 0);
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

int main(void) {
    Browser b = {0};
    IzLayeredSession *l = &b.layered;
    controller = pthread_self();
    const char *self = "sdmc:/switch/nx2-brerun/nx2-brerun.nro";

    l->id = UINT64_C(0x0100000000001000);
    assert(iz_title_data_path(self, l->id, "nsz-", "-layeredfs", true, l->data, sizeof l->data));
    l->screen = IZ_LFS_SETTINGS;
    l->cursor = IZ_LAYERED_MODS_ROW;
    l->nsz = true;
    l->settings_only = true;
    l->profile_slot = 3;

    stall("/modsets");
    request_list(&b, self, HidNpadButton_A);
    assert(b.dialog == DIALOG_LAYERED_WAIT && b.layered_work.compact_progress);
    wait_for_read();
    assert(finish_work(&b, HidNpadButton_B) && b.layered_work.back_requested);
    assert(b.layered_work.active && l->screen == IZ_LFS_SETTINGS);
    atomic_store(&hold, false);
    wait_for_completion(&b);
    assert(b.dialog == DIALOG_LAYERED && l->screen == IZ_LFS_SETTINGS);
    assert(l->cursor == IZ_LAYERED_MODS_ROW && !l->history_count);

    request_list(&b, self, HidNpadButton_A);
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODSETS && iz_modsets_count() == 2 && iz_modsets_edit_binding() == 3);
    assert(!strcmp(iz_modset_name(0), "Translation") && iz_modset_selected(0));
    assert(iz_layered_back(l));
    unreadable_item = "/modsets/Textures";
    request_list(&b, self, HidNpadButton_A);
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MESSAGE && strstr(l->message, "Could not read the mod folders"));
    assert(iz_modsets_count() == 2 && iz_modset_selected(0) && !iz_modset_missing(1));
    unreadable_item = NULL;
    assert(iz_layered_back(l));
    request_list(&b, self, HidNpadButton_A);
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODSETS);

    stall("/modsets.profiles");
    assert(request_profiles(&b, self, HidNpadButton_ZL));
    assert(b.dialog == DIALOG_LAYERED_WAIT);
    wait_for_read();
    finish_work(&b, 0);
    assert(b.layered_work.active);
    atomic_store(&hold, false);
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODPROFILES && l->edit_profile_slot == 3);
    assert(iz_modprofiles_count() == 1 && iz_modprofile_slot(0) == 3);
    assert(iz_layered_back(l));

    stall("/modsets.inbox");
    open_mod_inbox(&b, self);
    assert(b.dialog == DIALOG_LAYERED_WAIT);
    wait_for_read();
    atomic_store(&hold, false);
    wait_for_completion(&b);
    assert(l->screen == IZ_LFS_MODZIP && iz_modarchives_count() == 1);

    strcpy(l->mod_zip, iz_modarchive_name(0));
    assert(iz_modarchive_inspect(l->data, l->mod_zip, &l->mod_archive, l->message, sizeof l->message));
    iz_layered_show(l, IZ_LFS_MODZIP_CONFIRM);
    stall("/modsets");
    start_layered_work(&b, self, LAYERED_MOD_INSTALL);
    assert(sleep_disabled);
    wait_for_read();
    atomic_store(&hold, false);
    wait_for_completion(&b);
    assert(!sleep_disabled && l->screen == IZ_LFS_MESSAGE && strstr(l->message, "pack was installed"));
    assert(iz_modsets_count() == 3 && !strcmp(iz_modset_name(1), "NewPack") && !iz_modset_selected(1));
    assert(iz_layered_back(l) && l->screen == IZ_LFS_MODSETS);
}
