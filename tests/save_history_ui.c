#include "save_history.h"
#include "save_history_menu.h"
#include "save_backup.h"
#include "settings.h"
#include "layered/bridge.h"
#include "layered/modsets.h"
#include "layered/save_slot.h"
#include "layered/session.h"
#include <assert.h>
#include <errno.h>
#include <dirent.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <utime.h>
#include <unistd.h>

#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>

typedef struct { pthread_t id; void (*run)(void *); void *context; } Thread;
typedef sem_t UEvent;
typedef int Result;
#define waiterForUEvent(e) (e)
#define R_SUCCEEDED(c) ((c)==0)
#define R_FAILED(c) ((c)!=0)
static bool fail_create;
static atomic_bool block_read, block_names;
static atomic_int blocked_reads, blocked_names;
static unsigned starts, joins;
static _Thread_local bool reader_thread;
static void ueventCreate(UEvent *e,bool reset) { assert(reset && !sem_init(e,0,0)); }
static void ueventSignal(UEvent *e) { assert(!sem_post(e)); }
static void waitSingle(UEvent *e,uint64_t timeout) {
    assert(timeout==UINT64_MAX);
    int rc; do {rc=sem_wait(e);} while(rc && errno==EINTR);
    assert(!rc);
}
static int threadCreate(Thread *t,void (*run)(void *),void *context,void *stack,size_t bytes,int prio,int core) {
    (void)stack; (void)bytes; (void)prio; (void)core;
    t->run=run; t->context=context; return fail_create;
}
static void *entrypoint(void *context) {
    Thread *t=context; reader_thread=true; t->run(t->context); return NULL;
}
static int threadStart(Thread *t) { ++starts; return pthread_create(&t->id,NULL,entrypoint,t); }
static void threadWaitForExit(Thread *t) { ++joins; assert(!pthread_join(t->id,NULL)); }
static void threadClose(Thread *t) { (void)t; }
#include "../src/save_history_reader.h"

typedef uint64_t u64;
enum { HidNpadButton_A=1, HidNpadButton_B=2, HidNpadButton_L=4, HidNpadButton_R=8,
       grid_up=16, grid_down=32, HidNpadButton_Y=64, DIALOG_SAVE_HISTORY=1, DIALOG_SWITCH_SAVES=2 };
typedef enum { LAYERED_HISTORY_SAVE, LAYERED_HISTORY_TARGETS } LayeredAction;
typedef struct {
    IzSaveHistory history;
    IzSaveProfiles history_profiles;
    IzSaveHistoryRoute history_route;
    unsigned history_slot, history_active;
    size_t history_cursor, history_profile;
    bool history_details, history_loading, history_menu;
    bool history_list_loading, history_list_failed;
    unsigned history_shift;
    HistoryReader history_reader;
    HistoryAction history_job;
    size_t history_action;
    unsigned history_target, history_available, history_confirmable;
    unsigned history_keep;
    bool history_policy;
    char history_message[180];
    struct { uint64_t title_id; bool switch1; } options_game;
    uint64_t host_program_id;
    IzLayeredSession layered;
    bool layered_recovery_tools;
    int dialog;
} Browser;
static void start_layered_work(Browser *b, const char *self, LayeredAction action);
static unsigned save_dispatches[HISTORY_ACTION_COUNT], target_dispatches;
static bool pending, fail_sync;
static const char *skip_save_entry;

struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *dir) {
    if (reader_thread && atomic_load(&block_read)) {
        ++blocked_reads;
        while (atomic_load(&block_read)) usleep(100);
    }
    struct dirent *entry;
    do entry = __real_readdir(dir);
    while (entry && skip_save_entry && !strcmp(entry->d_name,skip_save_entry));
    return entry;
}
static const char *race_destination;
static const char *rename_during_write;
static unsigned stop_after_sync;
static bool resume_on_input;
static bool low_space, stop_after_ready, pause_after_ready, fail_ready_move;
static bool cut_after_publish, forbid_restore_publication;
static bool fail_export_parent_sync;
static char unconfirmed_export[IZ_HISTORY_PATH];
static bool fail_manual_parent_sync;
static bool fail_confirm_parent_sync;
static char unconfirmed_snapshot[IZ_HISTORY_PATH];
#define EXPORT_GAME_ROOT "sdmc:/BreRun/exports/0100000000001000"
static enum { SYNC_NO_FAULT, SYNC_STAGED_DIRECTORY, SYNC_PUBLISHED_SLOT } restore_sync_fault;
static char restore_game_root[IZ_HISTORY_PATH], restore_game_target[IZ_HISTORY_PATH];

static bool fail_restore_sync(int fd) {
    struct stat synced, root;
    if (!restore_sync_fault || fstat(fd, &synced) || !S_ISDIR(synced.st_mode)) return false;
    bool fail;
    if (restore_sync_fault == SYNC_STAGED_DIRECTORY) {
        char fd_path[40], path[1024];
        snprintf(fd_path, sizeof fd_path, "/proc/self/fd/%d", fd);
        ssize_t got = readlink(fd_path, path, sizeof path - 1);
        if (got < 0) return false;
        path[got] = 0;
        const char *stage = strstr(path, "/.restore-");
        const char *leaf = strrchr(path, '/');
        fail = stage && strstr(stage, "/tmp/") && leaf && !strcmp(leaf, "/chapter");
    } else {
        fail = !access(restore_game_target, F_OK) && !stat(restore_game_root, &root) &&
            synced.st_dev == root.st_dev && synced.st_ino == root.st_ino;
    }
    if (fail) restore_sync_fault = SYNC_NO_FAULT;
    return fail;
}

int __real_fsync(int fd);
int __wrap_fsync(int fd) {
    if (rename_during_write) {
        const char *path = rename_during_write;
        rename_during_write = NULL;
        assert(!iz_save_history_label(path, "Concurrent name"));
    }
    if (fail_sync) { fail_sync=false; errno=ENOSPC; return -1; }
    if (fail_restore_sync(fd)) { errno=EIO; return -1; }
    if (fail_export_parent_sync && unconfirmed_export[0]) {
        struct stat target, root;
        if (!fstat(fd, &target) && S_ISDIR(target.st_mode) && !stat(EXPORT_GAME_ROOT, &root) &&
            target.st_dev == root.st_dev && target.st_ino == root.st_ino) {
            fail_export_parent_sync = false;
            errno = EIO;
            return -1;
        }
    }
    if ((fail_manual_parent_sync || fail_confirm_parent_sync) && unconfirmed_snapshot[0]) {
        char folder[IZ_HISTORY_PATH];
        struct stat target, parent;
        assert(strlen(unconfirmed_snapshot) < sizeof folder);
        strcpy(folder, unconfirmed_snapshot);
        char *leaf = strrchr(folder, '/');
        assert(leaf);
        *leaf = 0;
        char record[IZ_HISTORY_PATH + sizeof ".verified"];
        assert(snprintf(record, sizeof record, "%s.verified", unconfirmed_snapshot) < (int)sizeof record);
        if (!fstat(fd, &target) && S_ISDIR(target.st_mode) && !stat(folder, &parent) &&
            target.st_dev == parent.st_dev && target.st_ino == parent.st_ino &&
            (fail_manual_parent_sync || !access(record, F_OK))) {
            fail_manual_parent_sync = false;
            fail_confirm_parent_sync = false;
            errno = EIO;
            return -1;
        }
    }
    if (race_destination) {
        assert(!mkdir(race_destination,0700));
        race_destination=NULL;
    }
    int result = __real_fsync(fd);
    if (!result && stop_after_sync && !--stop_after_sync) {
        if (!resume_on_input) _exit(86);
        puts("Copy paused");
        assert(!fflush(stdout) && getchar() == '\n');
    }
    return result;
}

int __real_statvfs(const char *, struct statvfs *);
int __wrap_statvfs(const char *path, struct statvfs *space) {
    const int result = __real_statvfs(path, space);
    if (!result && low_space) space->f_bavail = 0;
    return result;
}

int __real_renameat2(int, const char *, int, const char *, unsigned);
int __wrap_renameat2(int old_dir, const char *old_path, int new_dir, const char *new_path, unsigned flags) {
    const char *old_leaf = strrchr(old_path, '/'), *new_leaf = strrchr(new_path, '/');
    const bool publishing = old_leaf && new_leaf && strstr(old_path, "/.restore-") &&
        !strcmp(old_leaf, "/ready") && !strncmp(new_leaf, "/save-lfs-", 10);
    if (publishing) assert(!forbid_restore_publication);
    if (publishing && fail_ready_move) {
        fail_ready_move = false;
        errno = EIO;
        return -1;
    }
    const int result = __real_renameat2(old_dir, old_path, new_dir, new_path, flags);
    if (!result && fail_export_parent_sync &&
        !strncmp(new_path, EXPORT_GAME_ROOT "/slot-", sizeof(EXPORT_GAME_ROOT "/slot-") - 1)) {
        assert(strlen(new_path) < sizeof unconfirmed_export);
        strcpy(unconfirmed_export, new_path);
    }
    if (!result && fail_manual_parent_sync && strstr(old_path, "/.pending-manual-") &&
        strstr(new_path, "/manual-")) {
        assert(strlen(new_path) < sizeof unconfirmed_snapshot);
        strcpy(unconfirmed_snapshot, new_path);
    }
    if (!result && publishing && cut_after_publish) _exit(86);
    if (!result && stop_after_ready && strstr(old_path, "/.restore-") &&
        !strcmp(strrchr(old_path, '/'), "/tmp") && !strcmp(strrchr(new_path, '/'), "/ready")) {
        stop_after_ready = false;
        if (!pause_after_ready) _exit(86);
        puts("Copy ready");
        assert(!fflush(stdout) && getchar() == '\n');
    }
    return result;
}

int lfs_in_place(void) { return pending; }
int lfs_language_pending(void) { return false; }
static bool history_keyboard(const char *current, char out[64]) {
    (void)current;
    strcpy(out, "Odyssey 72 coins");
    return true;
}
static void history_profile_names_checked(IzSaveProfiles *p, IzSaveContinue run, void *context) {
    assert(reader_thread);
    if (!run(context)) return;
    if (atomic_load(&block_names)) {
        ++blocked_names;
        while (atomic_load(&block_names)) usleep(100);
    }
    if (p->count) strcpy(p->items[0].nickname, "Player");
}
static const char *ui_label(const char *text) { return text; }
#include "../src/save_history_input.inc"

// Keep this fixture focused on real save files and operation routing. The
// LayeredFS worker fixture covers the same dispatch asynchronously.
static void start_layered_work(Browser *b, const char *self, LayeredAction action) {
    switch (action) {
        case LAYERED_HISTORY_SAVE:
            assert(b->history_job == HISTORY_SNAPSHOT || b->history_job == HISTORY_RESTORE ||
                   b->history_job == HISTORY_EXPORT || b->history_job == HISTORY_CONFIRM_SNAPSHOT);
            ++save_dispatches[b->history_job];
            history_run_job(b, self);
            break;
        case LAYERED_HISTORY_TARGETS:
            ++target_dispatches;
            history_restore_targets(b, self);
            break;
    }
}

static void wait_list(Browser *b,const char *app) {
    for (unsigned i=0;i<10000 && b->history_list_loading;++i) {
        update_save_history(b,app,0);
        usleep(100);
    }
    assert(!b->history_list_loading && !b->history_list_failed);
}

static void open_and_wait(Browser *b,const char *app) {
    open_save_history(b,app);
    wait_list(b,app);
}

static unsigned configured_slot(Browser *b,const char *app) {
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH]; size_t count;
    assert(iz_save_history_roots(app,b->options_game.title_id,b->options_game.switch1,roots,&count) && count);
    return iz_save_history_active_slot(app, roots[0], history_game(b));
}

static void wait_details(Browser *b,const char *app) {
    for (unsigned i=0;i<5000 && b->history_loading;++i) {
        update_save_history(b,app,0);
        usleep(100);
    }
    assert(!b->history_loading);
}


static void folders(const char *path) {
    char dir[512];
    assert(strlen(path) < sizeof dir);
    strcpy(dir, path);
    for (char *p = dir; ; ++p) {
        if (*p != '/' && *p) continue;
        char c = *p;
        *p = 0;
        assert(!mkdir(dir, 0700) || errno == EEXIST);
        *p = c;
        if (!c) break;
    }
}

#define KAI "sdmc:/switch/nx2-brerun"
#define IZ "sdmc:/iz2s/modules/nx2-brerun"
#define GAME "/nsz-0100000000001000-layeredfs"
#define OLD "/nsz-0100000000001000"
#define UID "0123456789abcdef0123456789abcdef"

static void fixture(const char *path) {
    folders(path);
    char file[512];
    assert(snprintf(file, sizeof file, "%s/save.bin", path) < (int)sizeof file);
    FILE *f = fopen(file, "wb");
    assert(f && fwrite("coins",1,5,f)==5 && !fclose(f));
}

static void write_text(const char *path, const char *value) {
    FILE *f = fopen(path, "wb");
    assert(f && fputs(value, f) >= 0 && !fclose(f));
}

static void interrupted_metadata(const char *app) {
    const IzSaveHistoryGame game = {.switch1 = true};
    const char *root = "retry";
    const char *slot = "retry/save-lfs-1";
    const char *label = "retry/save-lfs-1.label";
    const char *old_label = "retry/save-lfs-1.label.previous";
    const char *label_tmp = "retry/save-lfs-1.label.tmp";
    const char *cfg = "retry/layered.cfg";
    const char *old_cfg = "retry/layered.cfg.previous";
    const char *cfg_tmp = "retry/layered.cfg.slot.tmp";
    const char *policy = "retry/save-lfs-1.retention";
    const char *old_policy = "retry/save-lfs-1.retention.previous";
    const char *policy_tmp = "retry/save-lfs-1.retention.tmp";
    char name[64], line[256];
    IzLayeredSettings settings = {.slot = 1};
    folders(slot);
    assert(iz_save_history_label(slot, "Old name") && iz_layered_settings_write(root, &settings));
    assert(iz_save_set_retention(slot, 5));
    FILE *f = fopen(cfg, "a");
    assert(f && fputs("future=keep\n", f) >= 0 && !fclose(f));

    for (unsigned step = 0; step < 2; ++step) {
        write_text(label_tmp, "Interrupted partial label");
        write_text(cfg_tmp, "slot=9\n");
        write_text(policy_tmp, "Partial policy");
        if (step) assert(!rename(label, old_label) && !rename(cfg, old_cfg) && !rename(policy, old_policy));
        iz_save_history_read_label(slot, name);
        assert(!strcmp(name, step ? "Second name" : "Old name"));
        assert(iz_layered_settings_read(root, &settings) && settings.slot == step + 1);
        fail_sync = true;
        assert(!iz_save_history_label(slot, "Interrupted retry"));
        iz_save_history_read_label(slot, name);
        assert(!strcmp(name, step ? "Second name" : "Old name"));
        write_text(label_tmp, "Different partial write");
        rename_during_write = slot;
        assert(iz_save_history_label(slot, step ? "Final name" : "Second name") && !rename_during_write);
        fail_sync = true;
        assert(!iz_save_history_activate(app, root, game, step + 2));
        assert(iz_layered_settings_read(root, &settings) && settings.slot == step + 1);
        write_text(cfg_tmp, "Another interrupted write");
        assert(iz_save_history_activate(app, root, game, step + 2));
        assert(iz_layered_settings_read(root, &settings) && settings.slot == step + 2);
        assert(access(label_tmp, F_OK) && errno == ENOENT && access(cfg_tmp, F_OK) && errno == ENOENT);
        unsigned old_keep = step ? 10 : 5, new_keep = step ? 0 : 10;
        assert(iz_save_retention(slot) == old_keep);
        fail_sync = true;
        assert(!iz_save_set_retention(slot, new_keep) && iz_save_retention(slot) == old_keep);
        write_text(policy_tmp, "Interrupted policy retry");
        rename_during_write = slot;
        assert(iz_save_set_retention(slot, new_keep) && !rename_during_write && iz_save_retention(slot) == new_keep);
        assert(access(policy_tmp, F_OK) && errno == ENOENT);
    }
    f = fopen(cfg, "r");
    bool retained = false;
    assert(f);
    while (fgets(line, sizeof line, f))
        if (!strcmp(line, "future=keep\n")) retained = true;
    assert(retained && !fclose(f));
    assert(!symlink("save-lfs-1.label", label_tmp) && !mkdir(cfg_tmp, 0700) && !mkdir(policy_tmp, 0700));
    assert(!iz_save_history_label(slot, "Rejected") && !iz_save_history_activate(app, root, game, 4));
    assert(!iz_save_set_retention(slot, 10) && iz_save_retention(slot) == 0);
    struct stat item;
    assert(!lstat(label_tmp, &item) && S_ISLNK(item.st_mode));
    assert(!lstat(cfg_tmp, &item) && S_ISDIR(item.st_mode));
    assert(!lstat(policy_tmp, &item) && S_ISDIR(item.st_mode));
    iz_save_history_read_label(slot, name);
    assert(!strcmp(name, "Final name") && iz_layered_settings_read(root, &settings) && settings.slot == 3);
    puts("Save history: interrupted name, slot and retention writes, previous-file recovery, failed retries and writer exclusion passed.");
}

// Drive the ordinary Snapshot/Restore menu and allow the Python fixture to
// verify independent source and destination trees after each process exits.
static int run_profile_action(char **argv) {
    Browser b = {.options_game={UINT64_C(0x0100000000001000),true}};
    const char *app=argv[1], *selected=argv[2], *fault=argv[4];
    const unsigned target=(unsigned)atoi(argv[3]);
    const bool confirm = !strcmp(fault,"confirm") || !strcmp(fault,"confirm-sync");
    open_and_wait(&b,app);
    assert(b.history_active==1);
    char path[IZ_HISTORY_PATH];
    for (;;) {
        assert(iz_save_history_path(&b.history,b.history_cursor,path));
        if (!strcmp(path,selected)) break;
        assert(b.history_cursor+1<b.history.count);
        update_save_history(&b,app,grid_down);
    }
    update_save_history(&b,app,HidNpadButton_Y);
    update_save_history(&b,app,HidNpadButton_A);
    if (target) {
        assert(b.history_target);
        if (!((b.history_available | b.history_confirmable) & (1u<<target))) {
            puts("Occupied");
            stop_history_reader(&b.history_reader);
            iz_save_history_free(&b.history);
            return 0;
        }
        if (confirm) assert(b.history_confirmable & (1u<<target));
        while (b.history_target!=target) update_save_history(&b,app,grid_down);
        update_save_history(&b,app,HidNpadButton_A);
    }
    assert(b.history_job==(target?HISTORY_RESTORE:HISTORY_SNAPSHOT));
    fail_sync=!strcmp(fault,"ENOSPC");
    low_space=!strcmp(fault,"low-space") || !strcmp(fault,"low-space-publish") || confirm;
    forbid_restore_publication=confirm;
    fail_ready_move=!strcmp(fault,"publish-ready") || !strcmp(fault,"low-space-publish");
    if (!strcmp(fault,"cut-claim")) stop_after_sync=1;
    else if (!strcmp(fault,"cut-copy") || !strcmp(fault,"pause-copy")) {
        // The receipt and parent directories are flushed before a profile file.
        stop_after_sync=4;
        resume_on_input=!strcmp(fault,"pause-copy");
    } else if (!strcmp(fault,"cut-ready") || !strcmp(fault,"pause-ready")) {
        stop_after_ready=true;
        pause_after_ready=!strcmp(fault,"pause-ready");
    } else if (!strcmp(fault,"cut-published")) {
        cut_after_publish=true;
    } else if (!strcmp(fault,"sync-stage") || !strcmp(fault,"sync-published") || !strcmp(fault,"confirm-sync")) {
        char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
        size_t count;
        assert(target && iz_save_history_roots(app,b.options_game.title_id,b.options_game.switch1,roots,&count));
        strcpy(restore_game_root,roots[0]);
        int length = snprintf(restore_game_target,sizeof restore_game_target,"%s/save-lfs-%u",roots[0],target);
        assert(length > 0 && (size_t)length < sizeof restore_game_target);
        restore_sync_fault = !strcmp(fault,"sync-stage") ? SYNC_STAGED_DIRECTORY : SYNC_PUBLISHED_SLOT;
    } else if (*fault && !fail_sync && !low_space && !fail_ready_move) skip_save_entry=fault;
    update_save_history(&b,app,0);
    assert(!restore_sync_fault && !stop_after_ready && !fail_ready_move && !cut_after_publish);
    puts(b.history_message);
    assert(b.history_active==1);
    stop_history_reader(&b.history_reader);
    iz_save_history_free(&b.history);
    return 0;
}

static void wait_blocked(atomic_int *n) {
    for (unsigned i=0;i<5000 && !atomic_load(n);++i) usleep(100);
    assert(atomic_load(n));
}

static uint64_t nanos(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}

static int blocked_details(const char *app, const char *one, const char *two) {
    Browser b={.options_game={UINT64_C(0x0100000000001000),true}};
    fixture(one); fixture(two);
    char file[512];
    snprintf(file,sizeof file,"%s/save.bin",two);
    write_text(file,"second slot");
    open_and_wait(&b,app);
    atomic_store(&block_read,true);
    update_save_history(&b,app,HidNpadButton_A); wait_blocked(&blocked_reads);
    uint64_t start=nanos();
    for (unsigned i=0;i<1000;++i) {
        assert(b.history_details && b.history_loading);
        update_save_history(&b,app,HidNpadButton_B);
        assert(!b.history_details && !b.history_loading);
        update_save_history(&b,app,HidNpadButton_A);
    }
    uint64_t elapsed=nanos()-start;
    assert(!joins && starts==1 && atomic_load(&block_read));
    update_save_history(&b,app,HidNpadButton_B);
    update_save_history(&b,app,HidNpadButton_R);
    assert(b.history_slot==2);
    atomic_store(&block_read,false); wait_list(&b,app);
    update_save_history(&b,app,HidNpadButton_A); wait_details(&b,app);
    assert(b.history_details && b.history_profiles.count==1 && b.history_profiles.items[0].bytes==11);
    update_save_history(&b,app,HidNpadButton_B);
    // Let the first attempt finish all SD reads but pause nickname resolution.
    // Reopen the very same path after its bytes change. Its prior result
    // must not be adopted even if the requested path still matches.
    atomic_store(&block_names,true);
    update_save_history(&b,app,HidNpadButton_A); wait_blocked(&blocked_names);
    update_save_history(&b,app,HidNpadButton_B);
    update_save_history(&b,app,HidNpadButton_A);
    write_text(file,"new version");
    FILE *f=fopen(file,"ab"); assert(f && fputs("!",f)>=0 && !fclose(f));
    atomic_store(&block_names,false); wait_details(&b,app);
    assert(b.history_details && b.history_profiles.items[0].bytes==12);
    update_save_history(&b,app,HidNpadButton_B);
    snprintf(file,sizeof file,"%s/broken",two);
    assert(!symlink("/missing",file));
    update_save_history(&b,app,HidNpadButton_A); wait_details(&b,app);
    assert(!b.history_details && b.history_message[0]);
    assert(!unlink(file));
    update_save_history(&b,app,HidNpadButton_A); wait_details(&b,app);
    assert(b.history_details && b.history_profiles.items[0].bytes==12);
    update_save_history(&b,app,HidNpadButton_B);
    update_save_history(&b,app,HidNpadButton_B);
    stop_history_reader(&b.history_reader);
    assert(joins==1 && starts==1);
    printf("1,000 cancel/reopens during blocked SD took %.3f ms on host. Slot change, stale same-path result, busy account lookup and read retry passed.\n",elapsed/1e6);
    return 0;
}

static int blocked_lists(void) {
    const char *app=KAI "/launcher.nro";
    Browser b={.options_game={UINT64_C(0x0100000000001000),true}};
    fixture(KAI GAME "/save-lfs-4/" UID);
    fixture(KAI GAME "/save-lfs-3.backups/manual-deadbeef-000/" UID);
    assert(iz_save_history_activate(app, KAI GAME, history_game(&b), 4));
    fixture(KAI "/nsz-0100000000002000-layeredfs/save-lfs-1/" UID);
    // Cold start and a failed creation can both return before opening any slot.
    fail_create=true; open_save_history(&b,app);
    assert(b.history_list_failed && !b.history_list_loading && !starts);
    atomic_store(&block_read,true); fail_create=false;
    update_save_history(&b,app,HidNpadButton_A); wait_blocked(&blocked_reads);
    uint64_t start=nanos();
    for(unsigned i=0;i<1000;++i) {
        update_save_history(&b,app,HidNpadButton_L);
        update_save_history(&b,app,HidNpadButton_R);
    }
    update_save_history(&b,app,HidNpadButton_L);
    assert(!b.history_slot && b.history_list_loading && !joins && starts==1);
    uint64_t elapsed=nanos()-start;
    atomic_store(&block_read,false); wait_list(&b,app);
    assert(b.history_active==4 && b.history_slot==3 && b.history.count==1 &&
           !strcmp(b.history.items[0].name,"manual-deadbeef-000"));
    // A previous game's still-running refresh can't publish into a new game,
    // even after leaving and reopening the same numbered page.
    atomic_store(&blocked_reads,0); atomic_store(&block_read,true);
    open_save_history_at(&b,app,3); wait_blocked(&blocked_reads);
    update_save_history(&b,app,HidNpadButton_B);
    assert(b.dialog==DIALOG_SWITCH_SAVES && !joins);
    b.options_game.title_id=UINT64_C(0x0100000000002000);
    open_save_history(&b,app);
    atomic_store(&block_read,false); wait_list(&b,app);
    assert(b.history_active==1 && b.history_slot==1 && b.history.count==1 &&
           strstr(b.history.slots[0],"0100000000002000") && !b.history.items[0].name[0]);
    // A real listing error has a retry affordance and recovers in place.
    const char *broken=KAI "/nsz-0100000000002000-layeredfs/save-lfs-2.backups";
    write_text(broken,"unreadable history");
    update_save_history(&b,app,HidNpadButton_R);
    for(unsigned i=0;i<10000 && b.history_list_loading;++i) { update_save_history(&b,app,0); usleep(100); }
    assert(b.history_list_failed && !b.history_list_loading && b.history_slot==2);
    assert(!unlink(broken));
    update_save_history(&b,app,HidNpadButton_A); wait_list(&b,app);
    assert(!b.history.count && b.history_active==1 && b.history_slot==2);
    update_save_history(&b,app,HidNpadButton_B);
    stop_history_reader(&b.history_reader);
    assert(starts==1 && joins==1);
    printf("2,001 slot changes during blocked SD took %.3f ms on host; relative active slot, later title, cancellation, failure and retry passed.\n",elapsed/1e6);
    return 0;
}

static int legacy_slot_ui(const char *app, const char *data, const char *earlier_data) {
    Browser b = {.options_game={UINT64_C(0x0100000000001000),true}};
    char alias[160], numbered[160], first[256], second[256], backup[256], alternate[256];
    snprintf(alias, sizeof alias, "%s/save-lfs", data);
    snprintf(numbered, sizeof numbered, "%s/save-lfs-1", data);
    snprintf(first, sizeof first, "%s/" UID, alias);
    snprintf(second, sizeof second, "%s/1234567890abcdef1234567890abcdef", alias);
    snprintf(backup, sizeof backup, "%s.backups/manual-aabbccdd-000/" UID, alias);
    snprintf(alternate, sizeof alternate, "%s/save-lfs/" UID, earlier_data);
    fixture(first);
    fixture(second);
    fixture(backup);
    fixture(alternate);
    assert(iz_save_history_activate(app, data, history_game(&b), 2));
    open_save_history_at(&b, app, 1);
    wait_list(&b, app);
    assert(b.history_active == 2 && b.history.count == 3 && !strcmp(b.history.slots[0], alias));
    assert(!b.history.items[0].name[0] && b.history.items[0].source == 0);
    assert(b.history.items[1].source != 0 && !strcmp(b.history.items[2].name, "manual-aabbccdd-000"));
    update_save_history(&b, app, HidNpadButton_A);
    wait_details(&b, app);
    assert(b.history_profiles.count == 2);
    update_save_history(&b, app, HidNpadButton_B);
    update_save_history(&b, app, HidNpadButton_Y);
    update_save_history(&b, app, grid_down);
    update_save_history(&b, app, HidNpadButton_A);
    assert(b.history_job == HISTORY_ACTIVATE);
    update_save_history(&b, app, 0);
    wait_list(&b, app);
    assert(b.history_active == 1 && configured_slot(&b, app) == 1 && access(numbered, F_OK) != 0 && errno == ENOENT);
    update_save_history(&b, app, grid_down);
    update_save_history(&b, app, grid_down);
    update_save_history(&b, app, HidNpadButton_Y);
    update_save_history(&b, app, HidNpadButton_A);
    assert(b.history_target == 2 && !(b.history_available & (1u << 1)));
    update_save_history(&b, app, HidNpadButton_B);
    update_save_history(&b, app, HidNpadButton_B);
    update_save_history(&b, app, HidNpadButton_B);
    folders(numbered);
    open_save_history_at(&b, app, 1);
    wait_list(&b, app);
    assert(b.history.count == 4 && !strcmp(b.history.slots[0], numbered));
    assert(!strcmp(b.history.slots[b.history.items[1].source], alias));
    HistoryAction actions[HISTORY_ACTION_COUNT];
    const size_t count = history_actions(&b.history, 1, actions);
    for (size_t i = 0; i < count; ++i) assert(actions[i] != HISTORY_ACTIVATE);
    assert(!access(first, F_OK) && !access(second, F_OK) && !access(backup, F_OK) && !access(alternate, F_OK));
    update_save_history(&b, app, HidNpadButton_B);
    stop_history_reader(&b.history_reader);
    puts("Earlier Slot 1 is active and occupied, both profiles open in History, and an empty numbered slot takes precedence.");
    return 0;
}

static void activate_listed_history(Browser *b, const char *app, bool fault) {
    assert(b->history.count && !b->history.items[0].name[0]);
    if (b->history_menu) update_save_history(b, app, HidNpadButton_B);
    update_save_history(b, app, HidNpadButton_Y);
    update_save_history(b, app, grid_down);
    update_save_history(b, app, HidNpadButton_A);
    assert(b->history_job == HISTORY_ACTIVATE);
    fail_sync = fault;
    update_save_history(b, app, 0);
    assert(!fail_sync);
}

static void activate_history_menu(Browser *b, const char *app, unsigned slot, bool fault) {
    open_save_history_at(b, app, slot);
    wait_list(b, app);
    activate_listed_history(b, app, fault);
}

static void expect_text(const char *path, const char *expected) {
    FILE *f = fopen(path, "rb");
    char content[512] = {0};
    assert(f && fread(content, 1, sizeof content - 1, f) == strlen(expected));
    assert(feof(f) && !ferror(f) && !fclose(f) && !strcmp(content, expected));
}

static int self_slot_ui(const char *app, const char *data, uint64_t title, bool switch1) {
    Browser b = {.options_game={title, switch1}};
    char config[IZ_HISTORY_PATH], previous[IZ_HISTORY_PATH], selection[IZ_HISTORY_PATH];
    char legacy[IZ_HISTORY_PATH], prior[IZ_HISTORY_PATH], legacy_file[IZ_HISTORY_PATH], prior_file[IZ_HISTORY_PATH];
    snprintf(config, sizeof config, "%s/layered.cfg", data);
    snprintf(previous, sizeof previous, "%s/layered.cfg.previous", data);
    snprintf(selection, sizeof selection, "%s/modsets.enabled", data);
    snprintf(legacy, sizeof legacy, "%s/save-lfs/" UID, data);
    snprintf(prior, sizeof prior, "%s/save-lfs-3/" UID, data);
    fixture(legacy);
    fixture(prior);
    snprintf(legacy_file, sizeof legacy_file, "%s/save-lfs/" UID "/save.bin", data);
    snprintf(prior_file, sizeof prior_file, "%s/save-lfs-3/" UID "/save.bin", data);
    write_text(legacy_file, "old slot 1 progress");
    write_text(prior_file, "old slot 3 progress");
    const unsigned start = switch1 ? 3 : 0;
    const char *binding = "/slot=7\nTranslation\n";
    IzLayeredSettings settings = {.method=IZ_LAYERED_ENABLED, .mode=IZ_DONOR_TITLE,
                                 .donor=title|0xa, .slot=5, .self_slot=start, .self=true};
    assert(iz_layered_settings_write(data, &settings));
    FILE *future = fopen(config, "ab");
    assert(future && fputs("future=keep\n", future) >= 0 && !fclose(future));
    write_text(selection, binding);
    open_and_wait(&b, app);
    assert(b.history_active == start && b.history_slot == (start ? start : 1));
    b.layered_recovery_tools = true;
    b.layered.id = title;
    b.layered.nsz = switch1;
    b.layered.settings = settings;
    b.layered.profile_slot = 7;
    b.layered.preview_ready = true;
    snprintf(b.layered.data, sizeof b.layered.data, "%s", data);
    activate_history_menu(&b, app, 1, true);
    assert(strstr(b.history_message, "Could not set") && b.history_active == start);
    assert(b.layered.preview_ready && b.layered.settings.self_slot == start && b.layered.profile_slot == 7);
    assert(iz_layered_settings_read(data, &settings) && settings.self_slot == start);
    assert(!rename(config, previous));
    activate_history_menu(&b, app, 1, false);
    assert(strstr(b.history_message, "Slot 1 selected") && b.history_active == 1);
    assert(!b.layered.preview_ready && b.layered.settings.self_slot == 1);
    assert(b.layered.settings.slot == 5 && b.layered.profile_slot == 7);
    assert(iz_layered_settings_read(data, &settings) && settings.self_slot == 1 && settings.slot == 5);
    assert(settings.donor == (title|0xa) && settings.mode == IZ_DONOR_TITLE);
    FILE *updated = fopen(config, "rb");
    char record[512] = {0};
    assert(updated && fread(record, 1, sizeof record - 1, updated) && !fclose(updated));
    assert(strstr(record, "\nfuture=keep\n") && strstr(record, "\nself_slot=1\n"));
    expect_text(selection, binding);

    const char *malformed = "method=2\nmode=3\nslot=5\nself_slot=invalid\n";
    write_text(config, malformed);
    activate_history_menu(&b, app, 3, false);
    assert(!b.history_active && strstr(b.history_message, "Could not set"));
    expect_text(config, malformed);
    expect_text(selection, binding);
    expect_text(legacy_file, "old slot 1 progress");
    expect_text(prior_file, "old slot 3 progress");
    update_save_history(&b, app, HidNpadButton_B);
    stop_history_reader(&b.history_reader);
    puts("Save history: installed-copy slot, active marker, legacy folder, system save, interrupted writes and invalid settings passed.");
    return 0;
}

static int retained_slot_ui(const char *app, const char *data, uint64_t title) {
    Browser b = {.options_game={title, false}};
    IzLayeredSession *l = &b.layered;
    l->id = title;
    l->attempt = 100;
    l->screen = IZ_LFS_GAME_ERROR;
    snprintf(l->data, sizeof l->data, "%s", data);
    char config[IZ_HISTORY_PATH], selection[IZ_HISTORY_PATH];
    snprintf(config, sizeof config, "%s/layered.cfg", data);
    snprintf(selection, sizeof selection, "%s/modsets.enabled", data);
    char folder[IZ_HISTORY_PATH];
    snprintf(folder, sizeof folder, "%s/save-lfs/" UID, data);
    fixture(folder);
    for (unsigned slot = 2; slot <= 3; ++slot) {
        snprintf(folder, sizeof folder, "%s/save-lfs-%u/" UID, data, slot);
        fixture(folder);
    }
    const char *bound = "/slot=7\nTranslation\n";
    IzLayeredSettings cfg = {.method=IZ_LAYERED_ENABLED, .mode=IZ_DONOR_AUTO,
                             .slot=5, .self_slot=3, .self=true};
    assert(iz_layered_settings_write(data, &cfg));
    write_text(selection, bound);
    l->settings = cfg;
    l->profile_slot = 7;
    l->preview_ready = true;
    l->preview = (LfsPreview){.donor=title, .self=true, .pinned_launch_nonce=4};
    // Browsing cannot infer a future Automatic donor from the previous attempt.
    open_and_wait(&b, app);
    assert(b.history_active == 7 && !b.history_route.nonce);
    cfg.mode = IZ_DONOR_RANDOM;
    assert(iz_layered_settings_write(data, &cfg));
    open_and_wait(&b, app);
    assert(b.history_active == 7 && !b.history_route.nonce);
    cfg.mode = IZ_DONOR_AUTO;
    assert(iz_layered_settings_write(data, &cfg));
    b.layered_recovery_tools = true;

    // Evidence starts only after the actual launch confirmed the pinned donor.
    l->preview.pinned_launch_nonce = 0;
    open_and_wait(&b, app);
    assert(b.history_active == 7 && !b.history_route.nonce);
    l->preview.pinned_launch_nonce = 5;
    open_and_wait(&b, app);
    assert(b.history_active == 3 && b.history_slot == 3 && b.history_route.nonce == 5);
    update_save_history(&b, app, HidNpadButton_L); wait_list(&b, app);
    update_save_history(&b, app, HidNpadButton_L); wait_list(&b, app);
    assert(b.history_slot == 1);

    // A changed launch cannot silently convert an own-slot action to a donor-slot write.
    ++l->attempt;
    activate_listed_history(&b, app, false);
    assert(strstr(b.history_message, "Could not set") && l->settings.self_slot == 3);
    expect_text(selection, bound);
    --l->attempt;
    ++l->preview.pinned_launch_nonce;
    activate_listed_history(&b, app, false);
    assert(strstr(b.history_message, "Could not set") && l->settings.self_slot == 3);
    --l->preview.pinned_launch_nonce;
    strcpy(l->data, "sdmc:/changed-data-root");
    activate_listed_history(&b, app, false);
    assert(strstr(b.history_message, "Could not set") && l->settings.self_slot == 3);
    snprintf(l->data, sizeof l->data, "%s", data);
    IzLayeredSettings changed = cfg;
    changed.mode = IZ_DONOR_TITLE;
    changed.donor = title + 0x2000;
    assert(iz_layered_settings_write(data, &changed));
    activate_listed_history(&b, app, false);
    assert(strstr(b.history_message, "Could not set") && l->settings.self_slot == 3);
    expect_text(selection, bound);
    assert(iz_layered_settings_write(data, &cfg));

    activate_listed_history(&b, app, true);
    assert(strstr(b.history_message, "Could not set") && l->preview_ready);
    activate_listed_history(&b, app, false);
    assert(b.history_active == 1 && strstr(b.history_message, "using its installed copy") && !l->preview_ready);
    assert(iz_layered_settings_read(data, &cfg) && cfg.mode == IZ_DONOR_AUTO && cfg.self_slot == 1 && cfg.slot == 5);
    assert(l->settings.self_slot == 1 && l->settings.slot == 5 && l->profile_slot == 7);
    expect_text(selection, bound);
    update_save_history(&b, app, HidNpadButton_R); wait_list(&b, app);
    assert(b.history_slot == 2 && b.history_active == 1);
    activate_listed_history(&b, app, false);
    assert(b.history_active == 2 && l->settings.self_slot == 2 && l->profile_slot == 7);
    expect_text(selection, bound);
    open_and_wait(&b, app);
    assert(!l->preview_ready && b.history_active == 2 && b.history_route.nonce == 5);

    // A later failure with another donor using direct microSD edits the actual bound slot.
    l->preview = (LfsPreview){.donor=title+0x2000,.sdsaves=true,.pinned_launch_nonce=6};
    l->preview_ready = true;
    l->fallback_donor = title+0x2000;
    activate_history_menu(&b, app, 3, false);
    assert(b.history_active == 3 && l->settings.self_slot == 2 && l->profile_slot == 3);
    assert(!l->preview_ready && !l->fallback_donor && !b.history_route.nonce);
    assert(iz_layered_settings_read(data, &cfg) && cfg.mode == IZ_DONOR_AUTO && cfg.self_slot == 2 && cfg.slot == 5);
    expect_text(selection, "/slot=3\nTranslation\n");
    l->settings_only = true;
    l->screen = IZ_LFS_CONFIRM_ROUTE;
    l->preview.sdsaves = false;
    activate_history_menu(&b, app, 2, false);
    assert(l->profile_slot == 2 && l->settings.self_slot == 2 && l->settings.slot == 5);
    expect_text(selection, "/slot=2\nTranslation\n");
    l->settings_only = false;
    l->screen = IZ_LFS_GAME_ERROR;

    // With no mod binding, an own-slot retry still leaves its separate donor slot intact.
    assert(!unlink(selection));
    l->profile_slot = 0;
    l->preview = (LfsPreview){.donor=title, .self=true, .pinned_launch_nonce=7};
    l->preview_ready = true;
    activate_history_menu(&b, app, 3, false);
    assert(l->settings.slot == 5 && l->settings.self_slot == 3 && !l->profile_slot);
    assert(iz_layered_settings_read(data, &cfg) && cfg.self_slot == 3 && cfg.slot == 5);
    assert(access(selection, F_OK) && errno == ENOENT);

    cfg.self_slot = 0;
    assert(iz_layered_settings_write(data, &cfg));
    l->settings = cfg;
    l->preview.pinned_launch_nonce = 8;
    l->preview_ready = true;
    open_and_wait(&b, app);
    assert(!b.history_active && b.history_slot == 1 && b.history_route.nonce == 8);
    activate_listed_history(&b, app, false);
    assert(b.history_active == 1 && l->settings.self_slot == 1 && l->settings.slot == 5);
    assert(iz_layered_settings_read(data, &cfg) && cfg.mode == IZ_DONOR_AUTO && cfg.self_slot == 1 && cfg.slot == 5);
    snprintf(folder, sizeof folder, "%s/save-lfs/" UID "/save.bin", data);
    expect_text(folder, "coins");
    update_save_history(&b, app, HidNpadButton_B);
    stop_history_reader(&b.history_reader);
    puts("Save history: pinned Automatic own route, system save, stale attempt/data/config, repeated selections and direct SD donor retry passed.");
    return 0;
}

static void create_pending_manual_snapshot(Browser *b, const char *app) {
    open_and_wait(b, app);
    assert(b->history_slot == 1 && !b->history.items[b->history_cursor].name[0]);
    const size_t count = b->history.count;
    update_save_history(b, app, HidNpadButton_Y);
    update_save_history(b, app, HidNpadButton_A);
    assert(b->history_job == HISTORY_SNAPSHOT);
    const unsigned before = save_dispatches[HISTORY_SNAPSHOT];
    unconfirmed_snapshot[0] = 0;
    fail_manual_parent_sync = true;
    update_save_history(b, app, 0);
    assert(!fail_manual_parent_sync && unconfirmed_snapshot[0]);
    assert(save_dispatches[HISTORY_SNAPSHOT] == before + 1);
    assert(b->history.count == count + 1 && strstr(b->history_message, "unconfirmed"));
    const char *leaf = strrchr(unconfirmed_snapshot, '/');
    assert(leaf && strstr(b->history_message, leaf + 1));
    assert(!access(unconfirmed_snapshot, F_OK));
    char selected[IZ_HISTORY_PATH];
    assert(iz_save_history_path(&b->history, b->history_cursor, selected) &&
           !strcmp(selected, unconfirmed_snapshot));
    assert(b->history.items[b->history_cursor].unconfirmed);
    char seal[IZ_HISTORY_PATH];
    assert(snprintf(seal, sizeof seal, "%s/.brerun-snapshot-seal", selected) < (int)sizeof seal);
    assert(!access(seal, F_OK));
    char guard[IZ_HISTORY_PATH];
    struct stat guard_info;
    assert(snprintf(guard, sizeof guard, "%s/.brerun-snapshot-pending", selected) < (int)sizeof guard);
    assert(!lstat(guard, &guard_info) && S_ISREG(guard_info.st_mode) && guard_info.st_size > 0);
}

static void confirm_selected_manual_snapshot(Browser *b, const char *app) {
    HistoryAction actions[HISTORY_ACTION_COUNT];
    assert(history_actions(&b->history, b->history_cursor, actions) == 1 &&
           actions[0] == HISTORY_CONFIRM_SNAPSHOT);
    const unsigned before = save_dispatches[HISTORY_CONFIRM_SNAPSHOT];
    update_save_history(b, app, HidNpadButton_Y);
    assert(b->history_menu);
    update_save_history(b, app, HidNpadButton_A);
    assert(b->history_job == HISTORY_CONFIRM_SNAPSHOT &&
           save_dispatches[HISTORY_CONFIRM_SNAPSHOT] == before);
    update_save_history(b, app, 0);
    assert(!b->history_job && save_dispatches[HISTORY_CONFIRM_SNAPSHOT] == before + 1);
}

static void manual_snapshot_late_commit_failure(void) {
    const char *app = KAI "/launcher.nro";
    const char *slot = KAI "/nsz-0100000000003000-layeredfs/save-lfs-1";
    const char *legacy = KAI "/nsz-0100000000003000-layeredfs/save-lfs-1.backups/manual-legacy-000";
    Browser b = {.options_game={UINT64_C(0x0100000000003000),true}};
    char source[IZ_HISTORY_PATH], old[IZ_HISTORY_PATH];
    assert(snprintf(source, sizeof source, "%s/" UID, slot) < (int)sizeof source);
    assert(snprintf(old, sizeof old, "%s/" UID, legacy) < (int)sizeof old);
    fixture(source);
    fixture(old); // Legacy markerless snapshots remain usable.
    create_pending_manual_snapshot(&b, app);
    assert(b.history.count == 3 && b.history_active == 1);
    const size_t selected = b.history_cursor;
    char published[IZ_HISTORY_PATH];
    strcpy(published, unconfirmed_snapshot);
    HistoryAction actions[HISTORY_ACTION_COUNT];
    assert(history_actions(&b.history, selected, actions) == 1 && actions[0] == HISTORY_CONFIRM_SNAPSHOT);
    bool old_found = false;
    for (size_t i = 0; i < b.history.count; ++i) {
        assert(iz_save_history_path(&b.history, i, source));
        if (strcmp(source, legacy)) continue;
        assert(!b.history.items[i].unconfirmed);
        assert(history_actions(&b.history, i, actions) > 0 && actions[0] == HISTORY_RESTORE);
        old_found = true;
    }
    assert(old_found);
    confirm_selected_manual_snapshot(&b, app);
    assert(!strcmp(b.history_message, "Snapshot write confirmed."));
    assert(b.history.count == 3 && b.history_cursor == selected && b.history_active == 1 && b.history_slot == 1);
    assert(iz_save_history_path(&b.history, b.history_cursor, source) && !strcmp(source, published));
    assert(!b.history.items[b.history_cursor].unconfirmed);
    assert(history_actions(&b.history, b.history_cursor, actions) > 1 && actions[0] == HISTORY_RESTORE);
    char pending_path[IZ_HISTORY_PATH];
    assert(snprintf(pending_path, sizeof pending_path, "%s/.brerun-snapshot-seal", published) < (int)sizeof pending_path);
    assert(access(pending_path, F_OK) && errno == ENOENT);
    assert(snprintf(pending_path, sizeof pending_path, "%s/.brerun-snapshot-pending", published) < (int)sizeof pending_path);
    assert(access(pending_path, F_OK) && errno == ENOENT);
    assert(snprintf(source, sizeof source, "%s/" UID "/save.bin", slot) < (int)sizeof source);
    FILE *f = fopen(source, "rb");
    char bytes[8] = {0};
    assert(f && fread(bytes, 1, sizeof bytes, f) == 5 && !fclose(f) && !strcmp(bytes, "coins"));

    create_pending_manual_snapshot(&b, app);
    strcpy(published, unconfirmed_snapshot);
    const size_t count_before_retry = b.history.count;
    const size_t cursor_before_retry = b.history_cursor;
    fail_confirm_parent_sync = true;
    confirm_selected_manual_snapshot(&b, app);
    assert(!fail_confirm_parent_sync && !strcmp(b.history_message, "Snapshot is visible. Card write unconfirmed."));
    assert(b.history.count == count_before_retry && b.history_cursor == cursor_before_retry &&
           b.history_active == 1 && b.history_slot == 1 && b.history.items[b.history_cursor].unconfirmed);
    assert(iz_save_history_path(&b.history, b.history_cursor, source) && !strcmp(source, published));
    assert(history_actions(&b.history, b.history_cursor, actions) == 1 && actions[0] == HISTORY_CONFIRM_SNAPSHOT);
    assert(snprintf(pending_path, sizeof pending_path, "%s/.brerun-snapshot-seal", published) < (int)sizeof pending_path);
    assert(!access(pending_path, F_OK));
    assert(snprintf(pending_path, sizeof pending_path, "%s/.brerun-snapshot-pending", published) < (int)sizeof pending_path);
    assert(!access(pending_path, F_OK));
    update_save_history(&b, app, HidNpadButton_Y);
    assert(b.history_menu && b.history_action == 0);
    update_save_history(&b, app, HidNpadButton_B);
    assert(!b.history_menu && b.history_cursor == cursor_before_retry);
    confirm_selected_manual_snapshot(&b, app);
    assert(!strcmp(b.history_message, "Snapshot write confirmed.") &&
           !b.history.items[b.history_cursor].unconfirmed);

    create_pending_manual_snapshot(&b, app);
    strcpy(published, unconfirmed_snapshot);
    char file[IZ_HISTORY_PATH];
    assert(snprintf(file, sizeof file, "%s/" UID "/save.bin", published) < (int)sizeof file);
    write_text(file, "tampered");
    const size_t count_before_tamper = b.history.count;
    const size_t cursor_before_tamper = b.history_cursor;
    confirm_selected_manual_snapshot(&b, app);
    assert(!strcmp(b.history_message, "Could not verify the snapshot against its saved proof or original slot."));
    assert(b.history.count == count_before_tamper && b.history_cursor == cursor_before_tamper &&
           b.history_active == 1 && b.history.items[b.history_cursor].unconfirmed);
    assert(iz_save_history_path(&b.history, b.history_cursor, source) && !strcmp(source, published));
    assert(history_actions(&b.history, b.history_cursor, actions) == 1 && actions[0] == HISTORY_CONFIRM_SNAPSHOT);
    assert(snprintf(pending_path, sizeof pending_path, "%s/.brerun-snapshot-seal", published) < (int)sizeof pending_path);
    assert(!access(pending_path, F_OK));
    assert(snprintf(pending_path, sizeof pending_path, "%s/.brerun-snapshot-pending", published) < (int)sizeof pending_path);
    assert(!access(pending_path, F_OK));
    update_save_history(&b, app, HidNpadButton_Y);
    assert(b.history_menu && b.history_action == 0);
    update_save_history(&b, app, HidNpadButton_B);
    assert(!b.history_menu && b.history_cursor == cursor_before_tamper);
    stop_history_reader(&b.history_reader);
    iz_save_history_free(&b.history);
    puts("Save history: pending snapshot confirmation, final sync retry, tamper refusal and markerless legacy compatibility passed.");
}

int main(int argc, char **argv) {
    if (argc==3 && !strcmp(argv[1],"--returned-slot")) {
        char path[IZ_HISTORY_PATH];
        assert(iz_snapshot_returned_slot(argv[2], 0x111, 0x222, path, sizeof path) == IZ_SAVE_BACKUP_DONE);
        puts(path);
        return 0;
    }
    if (argc==2 && !strcmp(argv[1],"--retained-kai"))
        return retained_slot_ui(KAI "/launcher.nro", KAI "/nup-0400000000001000", UINT64_C(0x0400000000001000));
    if (argc==2 && !strcmp(argv[1],"--retained-iz")) {
        folders("sdmc:/iz2s");
        write_text("sdmc:/iz2s/iz2sciv-sd-manifest.json","{\"format\":\"iz2sciv.sd.v1\"}");
        return retained_slot_ui(IZ "/launcher.nro", IZ "/nup-0400000000001000", UINT64_C(0x0400000000001000));
    }
    if (argc==2 && !strcmp(argv[1],"--self-kai"))
        return self_slot_ui(KAI "/launcher.nro", KAI GAME, UINT64_C(0x0100000000001000), true);
    if (argc==2 && !strcmp(argv[1],"--self-iz")) {
        folders("sdmc:/iz2s");
        write_text("sdmc:/iz2s/iz2sciv-sd-manifest.json","{\"format\":\"iz2sciv.sd.v1\"}");
        return self_slot_ui(IZ "/launcher.nro", IZ "/nup-0400000000001000", UINT64_C(0x0400000000001000), false);
    }
    if (argc==2 && !strcmp(argv[1],"--alias-kai")) return legacy_slot_ui(KAI "/launcher.nro", KAI GAME, IZ OLD);
    if (argc==2 && !strcmp(argv[1],"--alias-iz")) {
        folders("sdmc:/iz2s");
        write_text("sdmc:/iz2s/iz2sciv-sd-manifest.json","{\"format\":\"iz2sciv.sd.v1\"}");
        return legacy_slot_ui(IZ "/launcher.nro", IZ GAME, KAI OLD);
    }
    if (argc==2 && !strcmp(argv[1],"--lists")) return blocked_lists();
    if (argc==2 && !strcmp(argv[1],"--blocked")) return blocked_details(KAI "/launcher.nro",KAI GAME "/save-lfs-1/" UID,KAI GAME "/save-lfs-2/" UID);
    if (argc==2 && !strcmp(argv[1],"--blocked-iz")) {
        folders("sdmc:/iz2s");
        write_text("sdmc:/iz2s/iz2sciv-sd-manifest.json","{\"format\":\"iz2sciv.sd.v1\"}");
        return blocked_details(IZ "/launcher.nro",IZ GAME "/save-lfs-1/" UID,IZ GAME "/save-lfs-2/" UID);
    }
    if (argc==5) return run_profile_action(argv);
    assert(argc==1);
    Browser b = {.options_game={UINT64_C(0x010000000000100a),true}};
    const char *apps[] = {KAI "/launcher.nro", IZ "/launcher.nro"};
    interrupted_metadata(apps[0]);
    fixture(KAI GAME "/save-lfs-1/" UID);
    {
        const char *selection = KAI GAME "/modsets.enabled";
        const char *named = KAI GAME "/modsets.profiles/test/modsets.enabled";
        folders(KAI GAME "/modsets.profiles/test");
        write_text(named, "/slot=7\nTranslation\nTextures\n");
        write_text(selection, "/slot=7\nTranslation\nTextures\n");
        assert(configured_slot(&b, apps[0]) == 7);
        assert(configured_slot(&b, apps[1]) == 7);
        fail_sync = true;
        assert(!iz_save_history_activate(apps[1], KAI GAME, history_game(&b), 6));
        assert(configured_slot(&b, apps[1]) == 7);
        assert(iz_save_history_activate(apps[0], KAI GAME, history_game(&b), 6));
        assert(configured_slot(&b, apps[1]) == 6);
        char bytes[128] = {0};
        FILE *f = fopen(selection, "rb");
        assert(f && fread(bytes, 1, sizeof bytes, f) > 0 && !fclose(f));
        assert(!strcmp(bytes, "/slot=6\nTranslation\nTextures\n"));
        assert(iz_modsets_binding(KAI GAME "/modsets.profiles/test") == 7);
        write_text(selection, "/slot=bad\n");
        assert(!configured_slot(&b, apps[0]));
        assert(!iz_save_history_activate(apps[0], KAI GAME, history_game(&b), 5));
        assert(!unlink(selection));
        puts("Save history: mod-bound slot read and reassignment, named preset, corrupt list and failed write passed.");
    }
    fixture(IZ OLD "/save-lfs.backups/1234567890abcdef-000/" UID);
    folders(IZ OLD "/save-lfs.backups/.pending-1234567890abcdef-000");
    folders(IZ OLD "/save-lfs.backups/random-directory");
    for (size_t i=0; i<2; ++i) {
        const char *app=apps[i];
        open_and_wait(&b,app);
        assert(b.dialog==DIALOG_SAVE_HISTORY && b.history_slot==1 && b.history.count==2);
        assert(!b.history.items[0].name[0]);
        update_save_history(&b,app,grid_down);
        update_save_history(&b,app,HidNpadButton_A);
        wait_details(&b,app);
        assert(b.history_details && b.history_profiles.count==1);
        assert(!strcmp(b.history_profiles.items[0].uid, UID));
        assert(b.history_profiles.items[0].bytes==5 && b.history_profiles.items[0].files==1);
        update_save_history(&b,app,HidNpadButton_B);
        update_save_history(&b,app,HidNpadButton_L); wait_list(&b,app);
        assert(b.history_slot==9 && !b.history.count);
        update_save_history(&b,app,HidNpadButton_R); wait_list(&b,app);
        assert(b.history.count==2 && b.history_slot==1);
        update_save_history(&b,app,HidNpadButton_B);
        assert(b.dialog==DIALOG_SWITCH_SAVES && !b.history.items);
    }
    open_and_wait(&b, apps[0]);
    update_save_history(&b, apps[0], HidNpadButton_Y);
    assert(b.history_menu);
    pending = true;
    update_save_history(&b, apps[0], HidNpadButton_A);
    assert(b.history_job == HISTORY_SNAPSHOT && !save_dispatches[HISTORY_SNAPSHOT]);
    update_save_history(&b, apps[0], 0);
    assert(!b.history_job && strstr(b.history_message, "Finish recovering") && b.history.count == 2);
    assert(save_dispatches[HISTORY_SNAPSHOT] == 1);
    assert(access(KAI GAME "/save-lfs-1.backups", F_OK) && errno == ENOENT);
    pending = false;
    update_save_history(&b, apps[0], HidNpadButton_A);
    assert(b.history_job == HISTORY_SNAPSHOT);
    update_save_history(&b, apps[0], 0);
    assert(b.history.count == 3 && !b.history_job && !b.history_menu);
    assert(save_dispatches[HISTORY_SNAPSHOT] == 2);
    assert(!strncmp(b.history.items[b.history_cursor].name, "manual-", 7));
    update_save_history(&b, apps[0], HidNpadButton_Y);
    update_save_history(&b, apps[0], HidNpadButton_A);
    assert(b.history_target == 2 && target_dispatches == 1);
    update_save_history(&b, apps[0], grid_down);
    assert(b.history_target==3);
    update_save_history(&b, apps[0], HidNpadButton_A);
    assert(b.history_job==HISTORY_RESTORE);
    folders(KAI GAME "/save-lfs-3");
    update_save_history(&b, apps[0], 0);
    assert(b.history_slot==1 && !b.history_target && b.history_menu);
    update_save_history(&b, apps[0], HidNpadButton_A);
    update_save_history(&b, apps[0], HidNpadButton_A);
    update_save_history(&b, apps[0], 0);
    assert(b.history_slot==2 && b.history_active==1 && b.history.count==1);
    assert(target_dispatches == 2 && save_dispatches[HISTORY_RESTORE] == 2);
    FILE *restored=fopen(KAI GAME "/save-lfs-2/" UID "/save.bin","rb");
    char bytes[8]={0};
    assert(restored && fread(bytes,1,sizeof bytes,restored)==5 && !fclose(restored) && !strcmp(bytes,"coins"));
    update_save_history(&b, apps[0], HidNpadButton_B);
    open_and_wait(&b, apps[0]);
    update_save_history(&b, apps[0], HidNpadButton_R); wait_list(&b,apps[0]);
    update_save_history(&b, apps[0], HidNpadButton_Y);
    update_save_history(&b, apps[0], grid_down);
    update_save_history(&b, apps[0], HidNpadButton_A);
    update_save_history(&b, apps[0], 0);
    assert(b.history_active == 2 && !b.history_menu && !save_dispatches[HISTORY_ACTIVATE]);
    update_save_history(&b, apps[0], HidNpadButton_B);
    open_and_wait(&b, apps[1]);
    assert(b.history_slot==2 && b.history_active==2);
    update_save_history(&b, apps[1], HidNpadButton_B);
    open_and_wait(&b, apps[0]);
    update_save_history(&b, apps[0], HidNpadButton_Y);
    update_save_history(&b, apps[0], grid_down);
    update_save_history(&b, apps[0], grid_down);
    update_save_history(&b, apps[0], HidNpadButton_A);
    update_save_history(&b, apps[0], 0);
    assert(!b.history_menu && !strcmp(b.history.items[0].label,"Odyssey 72 coins"));
    assert(!save_dispatches[HISTORY_RENAME]);
    update_save_history(&b, apps[0], HidNpadButton_A);
    wait_details(&b,apps[0]);
    assert(!strcmp(b.history_profiles.items[0].nickname, "Player"));
    update_save_history(&b, apps[0], HidNpadButton_B);
    update_save_history(&b, apps[0], HidNpadButton_B);
    assert(!iz_save_history_label(KAI GAME "/save-lfs-2", "bad\nlabel"));
    char saved_name[64];
    fail_sync=true;
    assert(!iz_save_history_label(KAI GAME "/save-lfs-2", "failed write"));
    iz_save_history_read_label(KAI GAME "/save-lfs-2", saved_name);
    assert(!strcmp(saved_name, "Odyssey 72 coins"));
    open_and_wait(&b, apps[0]);
    update_save_history(&b, apps[0], HidNpadButton_Y);
    for (int i=0;i<3;++i) update_save_history(&b, apps[0], grid_down);
    update_save_history(&b, apps[0], HidNpadButton_A);
    update_save_history(&b, apps[0], 0);
    assert(!b.history_menu && strstr(b.history_message, "/BreRun/exports/0100000000001000/slot-2-"));
    assert(save_dispatches[HISTORY_EXPORT] == 1);
    update_save_history(&b, apps[0], HidNpadButton_Y);
    for (int i=0;i<3;++i) update_save_history(&b, apps[0], grid_down);
    update_save_history(&b, apps[0], HidNpadButton_A);
    fail_export_parent_sync = true;
    update_save_history(&b, apps[0], 0);
    assert(!fail_export_parent_sync && unconfirmed_export[0] && save_dispatches[HISTORY_EXPORT] == 2);
    assert(strstr(b.history_message, "unconfirmed") && strstr(b.history_message, unconfirmed_export + 5));
    assert(!access(unconfirmed_export, F_OK));
    char exported[512], second[512], file[600];
    assert(iz_save_history_export(KAI GAME "/save-lfs-2", b.options_game.title_id, 2, exported) == IZ_SAVE_BACKUP_DONE);
    assert(iz_save_history_export(KAI GAME "/save-lfs-2", b.options_game.title_id, 2, second) == IZ_SAVE_BACKUP_DONE);
    assert(strcmp(exported,second));
    snprintf(file, sizeof file, "%s/" UID "/save.bin",exported);
    FILE *copy=fopen(file,"rb");
    memset(bytes,0,sizeof bytes);
    assert(copy && fread(bytes,1,sizeof bytes,copy)==5 && !fclose(copy) && !strcmp(bytes,"coins"));
    fail_sync=true;
    assert(iz_save_history_export(KAI GAME "/save-lfs-2", b.options_game.title_id, 2, second) ==
           IZ_SAVE_BACKUP_ERROR && !second[0]);
    update_save_history(&b, apps[0], HidNpadButton_B);
    FILE *cfg = fopen(KAI GAME "/layered.cfg", "ab");
    assert(cfg && fputs("future=keep\n",cfg)>=0 && !fclose(cfg));
    fail_sync=true;
    assert(!iz_save_history_activate(apps[0], KAI GAME, history_game(&b), 1));
    IzLayeredSettings retained;
    assert(iz_layered_settings_read(KAI GAME,&retained) && retained.slot==2);
    assert(iz_save_history_activate(apps[0], KAI GAME, history_game(&b), 1));
    cfg=fopen(KAI GAME "/layered.cfg","rb");
    char text[1024]={0};
    assert(cfg && fread(text,1,sizeof text-1,cfg)>0 && !fclose(cfg) && strstr(text,"future=keep\n"));
    fail_sync=true;
    assert(iz_copy_save_accounts_new(KAI GAME "/save-lfs-1", KAI GAME, "save-lfs-4", true, NULL)==IZ_SAVE_BACKUP_ERROR);
    assert(access(KAI GAME "/save-lfs-4", F_OK) && errno==ENOENT);
    assert(access(KAI GAME "/.pending-save-lfs-4", F_OK) && errno==ENOENT);
    race_destination=KAI GAME "/save-lfs-4";
    assert(iz_copy_save_accounts_new(KAI GAME "/save-lfs-1", KAI GAME, "save-lfs-4", true, NULL)==IZ_SAVE_BACKUP_ERROR);
    assert(!race_destination && !rmdir(KAI GAME "/save-lfs-4"));
    open_and_wait(&b, apps[0]);
    update_save_history(&b, apps[0],grid_down);
    update_save_history(&b, apps[0],HidNpadButton_Y);
    for (int i=0;i<3;++i) update_save_history(&b,apps[0],grid_down);
    update_save_history(&b,apps[0],HidNpadButton_A);
    update_save_history(&b,apps[0],0);
    assert(b.history.items[b.history_cursor].pinned);
    assert(iz_save_history_path(&b.history,b.history_cursor,file));
    assert(iz_save_history_is_pinned(file));
    fail_sync=true;
    update_save_history(&b,apps[0],HidNpadButton_Y);
    for (int i=0;i<3;++i) update_save_history(&b,apps[0],grid_down);
    update_save_history(&b,apps[0],HidNpadButton_A);
    update_save_history(&b,apps[0],0);
    assert(!b.history.items[b.history_cursor].pinned && !iz_save_history_is_pinned(file));
    assert(!iz_save_history_set_pin(file,true) && !iz_save_history_is_pinned(file));
    update_save_history(&b,apps[0],HidNpadButton_B);
    open_and_wait(&b, apps[0]);
    update_save_history(&b, apps[0],HidNpadButton_Y);
    for (int i=0;i<8;++i) update_save_history(&b,apps[0],grid_down);
    update_save_history(&b,apps[0],HidNpadButton_A);
    assert(b.history_policy && b.history_keep==0);
    update_save_history(&b,apps[0],grid_down);
    update_save_history(&b,apps[0],HidNpadButton_A);
    assert(!b.history_policy && iz_save_retention(KAI GAME "/save-lfs-1")==5);
    update_save_history(&b,apps[0],HidNpadButton_B);
    fixture("policy/" UID);
    enum { NUM = 12 };
    char shots[NUM][512], id[32];
    for (int i=0; i<NUM; ++i) {
        snprintf(id, sizeof id, "%016x", 100+i);
        assert(iz_snapshot_layered_saves("policy",id,shots[i],sizeof shots[i])==IZ_SAVE_BACKUP_DONE);
        assert(!access(shots[0],F_OK));
    }
    assert(iz_save_history_set_pin(shots[0], true));
    assert(iz_save_history_label(shots[1], "Different chapter"));
    snprintf(file, sizeof file, "%s/" UID "/save.bin", shots[2]);
    cfg=fopen(file,"wb"); assert(cfg && fwrite("unique",1,6,cfg)==6 && !fclose(cfg));
    snprintf(file, sizeof file, "%s/foreign.bin", shots[3]);
    cfg=fopen(file,"wb"); assert(cfg && !fclose(cfg));
    snprintf(file, sizeof file, "%s.managed", shots[4]);
    assert(!unlink(file));
    /* Adding a foreign file changed one directory's mtime. Set the intended
     * chronology explicitly rather than depending on the wall-clock second. */
    for (int i = 0; i < NUM; ++i) {
        struct utimbuf times = {.actime = 100 + i, .modtime = 100 + i};
        assert(!utime(shots[i], &times));
    }
    assert(iz_save_set_retention("policy",5) && iz_save_retention("policy")==5);
    char manual[512], new_auto[512];
    assert(iz_snapshot_layered_saves("policy","manual-test",manual,sizeof manual)==IZ_SAVE_BACKUP_DONE);
    assert(!access(shots[5],F_OK));
    assert(iz_snapshot_layered_saves("policy","ffffffffffffff00",new_auto,sizeof new_auto)==IZ_SAVE_BACKUP_DONE);
    for (int i=0;i<=4;++i) assert(!access(shots[i],F_OK));
    for (int i=5;i<=7;++i) assert(access(shots[i],F_OK) && errno==ENOENT);
    for (int i=8;i<NUM;++i) assert(!access(shots[i],F_OK));
    assert(!access(manual,F_OK) && !access(new_auto,F_OK));
    assert(iz_save_set_retention("policy",0) && !iz_save_retention("policy"));
    assert(!symlink("/missing", KAI GAME "/save-lfs-1/" UID "/broken"));
    open_and_wait(&b,apps[0]);
    update_save_history(&b,apps[0],HidNpadButton_A);
    wait_details(&b,apps[0]);
    assert(!b.history_details && b.history_message[0]);
    update_save_history(&b,apps[0],HidNpadButton_B);
    stop_history_reader(&b.history_reader);
    puts("Save history: both installations, old alias, profiles, bounded navigation and invalid entries passed.");
    manual_snapshot_late_commit_failure();
}
