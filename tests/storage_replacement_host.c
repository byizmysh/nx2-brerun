#include <stdatomic.h>
#include <stdbool.h>
typedef struct {
    atomic_bool cancelled, finished;
    bool measure;
    char error[512];
} IzNszImport;
#define main stock_storage_fixtures
#define __wrap_fsync fixture_fsync
#define __wrap_rename fixture_rename
#define __wrap_unlink fixture_unlink
#include "storage_cleanup.c"
#undef main
#undef __wrap_rename
#undef __wrap_fsync
#undef __wrap_unlink

// Run the actual command, confirmation, worker and rollback on a private card
// tree.
#include "storage.h"
#include "storage_review.h"
#include "save_history.h"
#include "settings.h"
#include "game_activity.h"
enum { GAME_OPTION_ACTIVITY=10, VIEW_LIBRARY=11 };
static void history_profile_names(IzSaveProfiles *p) { (void)p; }
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
typedef uint64_t u64;
typedef int Result;
#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_FAILED(rc) ((rc) != 0)
enum {
    HidNpadButton_B = 1,
    HidNpadButton_X = 2,
    HidNpadButton_Y = 4,
    HidNpadButton_R = 8,
    HidNpadButton_ZL = 16,
    HidNpadButton_A = 32,
    DIALOG_OPTIONS,
    DIALOG_STORAGE
};
typedef struct {
    pthread_t tid;
    void (*work)(void *);
    void *context;
} Thread;
static void *run_thread(void *arg) {
    Thread *t = arg;
    t->work(t->context);
    return NULL;
}
static Result threadCreate(Thread *t, void (*fn)(void *), void *c, void *s, size_t n, int p, int cpu) {
    (void)s;
    (void)n;
    (void)p;
    (void)cpu;
    t->work = fn;
    t->context = c;
    return 0;
}
static Result threadStart(Thread *t) { return pthread_create(&t->tid, NULL, run_thread, t); }
static void threadWaitForExit(Thread *t) { assert(!pthread_join(t->tid, NULL)); }
static void threadClose(Thread *t) { (void)t; }
typedef struct {
    IzStorageReport storage;
    BrActivityPage activity;
    unsigned game_option,view;
    IzLibraryEntry *items;
    IzArchiveExcluded *archive_excluded;
    size_t count,archive_excluded_count;
    BrFileReview *storage_review;
    bool options_from_layered, storage_scan, storage_verifying, storage_confirm, storage_pending;
    const char *storage_app;
    char storage_source[512], storage_import[512], storage_target[256];
    enum { STORAGE_VERIFY, STORAGE_CLEAN, STORAGE_UNDO, STORAGE_SCAN } storage_action;
    IzKitCheck storage_check;
    Thread storage_thread;
    atomic_bool storage_done, storage_cancel;
    atomic_uint_fast64_t storage_progress;
    uint64_t storage_shown;
    int dialog;
    struct {
        char path[512];
    } layered;
    struct {
        bool switch1;
        uint64_t title_id;
        char name[512];
        bool collection;
    } options_game;
} Browser;
static bool join_path(char out[512], const char *p, const char *q) {
    return snprintf(out, 512, "%s/%s", p, q) < 512;
}
static const char *view_path(Browser *b) {
    (void)b;
    return "sdmc:/Games";
}
static bool iz_switch1_import_member(const char *p, uint64_t m, char out[512], uint64_t *id, unsigned char *flags) {
    assert(!m && !flags);
    if (strcmp(p, "sdmc:/Games/example.nsz") || access(SRC "/source.id", R_OK))
        return false;
    strcpy(out, SRC);
    *id = ID;
    return true;
}
#include "storage_worker.inc"

#include "storage_input.inc"
static atomic_bool parked, release_park;
static bool mode(const char *setting) {
    const char *p = getenv("FAULT");
    return p && !strcmp(p, setting);
}
void cancel_file_copy(void);
int __wrap_fsync(int fd) {
    if (mode("cancel-write")) cancel_file_copy();
    char link[64], path[512] = {0};
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    ssize_t n = readlink(link, path, sizeof path - 1);
    if (n > 0) path[n] = 0;
    int rc = fixture_fsync(fd);
    if (!rc && mode("cut-copy") && strstr(path, "/.nsz-preparing-") && strstr(path, "/exefs/main")) _exit(86);
    return rc;
}
#include <stdarg.h>
int __real_open(const char *, int, ...);
int __wrap_open(const char *path, int flags, ...) {
    if ((flags & O_ACCMODE) == O_RDONLY && mode("bad-readback") && strstr(path, "/.nsz-preparing-") &&
        strstr(path, "/exefs/main")) {
        errno = EIO;
        return -1;
    }
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        int perms = va_arg(args, int);
        va_end(args);
        return __real_open(path, flags, perms);
    }
    return __real_open(path, flags);
}
int __wrap_rename(const char *a, const char *b) {
    int rc = fixture_rename(a, b);
    if (!rc && !strcmp(b, PARK)) {
        if (mode("cut-park"))
            _exit(86);
        if (mode("pause-park")) {
            atomic_store(&parked, true);
            while (!atomic_load(&release_park))
                usleep(100);
        }
    }
    if (!rc && !strcmp(b, TX "/committed") && mode("cut-commit"))
        _exit(86);
    return rc;
}
int __real_renameat2(int, const char *, int, const char *, unsigned);
int __wrap_renameat2(int from_dir, const char *from, int to_dir, const char *to, unsigned flags) {
    if (mode("race-retained") && strstr(to, "/.brerun-switch-recovered-")) {
        assert(!mkdir(to, 0777));
        char foreign[512];
        assert(snprintf(foreign, sizeof foreign, "%s/foreign", to) < (int)sizeof foreign);
        FILE *file = fopen(foreign, "wb");
        assert(file && fwrite("FOREIGN", 1, 7, file) == 7 && !fclose(file));
    }
    if (strstr(to, "0100000000002000-") &&
        (mode("race-new-empty") || mode("race-new-nonempty"))) {
        assert(!mkdir(to, 0777));
        if (mode("race-new-nonempty")) {
            char foreign[512];
            assert(snprintf(foreign, sizeof foreign, "%s/foreign", to) < (int)sizeof foreign);
            FILE *file = fopen(foreign, "wb");
            assert(file && fwrite("FOREIGN", 1, 7, file) == 7 && !fclose(file));
        }
    }
    int rc = __real_renameat2(from_dir, from, to_dir, to, flags);
    if (!rc && strstr(to, "/.brerun-ready-v2") && mode("cancel-ready")) cancel_file_copy();
    if (!rc && strstr(to, "0100000000002000-") && mode("cut-new")) _exit(86);
    return rc;
}
int __wrap_unlink(const char *p) {
    int rc = fixture_unlink(p);
    if (!rc && !strcmp(p, PARK "/romfs.bin/01") && mode("cut-purge"))
        _exit(86);
    return rc;
}
void menu_cleanup(const char *command) {
    const char *app = getenv("INSTALL");
    Browser b = {.options_game = {true, ID, "example.nsz",false}};
    open_storage(&b);
    assert(update_storage(&b, app, 0) && b.storage_verifying && b.storage_scan);
    for (unsigned i=0; b.storage_verifying && i<30000; ++i) {
        update_storage(&b, app, 0);
        if (b.storage_verifying) usleep(1000);
    }
    assert(!b.storage_verifying && !b.storage_scan && b.storage_target[0]);
    assert(update_storage(&b, app, !strcmp(command, "undo") ? HidNpadButton_ZL : HidNpadButton_R));
    assert(b.storage_confirm && !b.storage_verifying);
    if (!strcmp(command, "back")) {
        assert(update_storage(&b, app, HidNpadButton_B) && !b.storage_confirm && !b.storage_verifying);
        return;
    }
    assert(update_storage(&b, app, HidNpadButton_A) && b.storage_verifying);
    for (unsigned i = 0; b.storage_verifying && i < 60000; ++i) {
        if (atomic_load(&parked) && !atomic_load(&release_park)) {
            update_storage(&b, app, HidNpadButton_B);
            atomic_store(&release_park, true);
        }
        update_storage(&b, app, 0);
        if (b.storage_verifying)
            usleep(1000);
    }
    assert(!b.storage_verifying);
    printf("%d %s\n", b.storage_check.verified, b.storage_check.message);
}
typedef struct {
    bool replace_previous;
    uint64_t import_bytes;
    struct {
        uint64_t bytes;
        char folder[128];
    } previous_copy;
} IzLayeredSession;
static IzNszImport nsz_job;
static int import_calls;
static uint64_t free_bytes;
static bool iz_layered_free_space(uint64_t *n) {
    *n = free_bytes;
    return true;
}
static void r129_iz_nsz_import(IzNszImport *job) {
    ++import_calls;
    strcpy(job->error, "injected failure opening a synthetic import");
}
#include "import_decision.inc"

void simulated_import(uint64_t available) {
    IzLayeredSession state = {
        .replace_previous = true, .import_bytes = 4096, .previous_copy = {.bytes = 65536}};
    strcpy(state.previous_copy.folder, strrchr(COPY, '/') + 1);
    free_bytes = available;
    run_switch_import(&state);
    printf("import calls=%d err=%s\n", import_calls, nsz_job.error);
}
void old_fixture(void) { fixture(false); }
