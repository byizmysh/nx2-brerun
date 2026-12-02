#include "save_history.h"
#include "save_history_menu.h"
#include "save_backup.h"
#include "settings.h"
#include "layered/bridge.h"
#include "layered/modsets.h"
#include <assert.h>
#include <errno.h>
#include <dirent.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <utime.h>
#include <unistd.h>

typedef uint64_t u64;
enum { HidNpadButton_A=1, HidNpadButton_B=2, HidNpadButton_L=4, HidNpadButton_R=8,
       grid_up=16, grid_down=32, HidNpadButton_Y=64, DIALOG_SAVE_HISTORY=1, DIALOG_SWITCH_SAVES=2 };
typedef struct {
    IzSaveHistory history;
    IzSaveProfiles history_profiles;
    unsigned history_slot, history_active;
    size_t history_cursor, history_profile;
    bool history_details, history_menu;
    HistoryAction history_job;
    size_t history_action;
    unsigned history_target, history_available;
    unsigned history_keep;
    bool history_policy;
    char history_message[180];
    struct { uint64_t title_id; bool switch1; } options_game;
    int dialog;
} Browser;
static bool pending, fail_sync;
static const char *skip_save_entry;

struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *dir) {
    struct dirent *entry;
    do entry = __real_readdir(dir);
    while (entry && skip_save_entry && !strcmp(entry->d_name,skip_save_entry));
    return entry;
}
static const char *race_destination;
static const char *rename_during_write;
int __real_fsync(int fd);
int __wrap_fsync(int fd) {
    if (rename_during_write) {
        const char *path = rename_during_write;
        rename_during_write = NULL;
        assert(!iz_save_history_label(path, "Concurrent name"));
    }
    if (fail_sync) { fail_sync=false; errno=ENOSPC; return -1; }
    if (race_destination) {
        assert(!mkdir(race_destination,0700));
        race_destination=NULL;
    }
    return __real_fsync(fd);
}

int lfs_in_place(void) { return pending; }
int lfs_language_pending(void) { return false; }
static bool history_keyboard(const char *current, char out[64]) {
    (void)current;
    strcpy(out, "Odyssey 72 coins");
    return true;
}
static void history_profile_names(IzSaveProfiles *p) {
    if (p->count) strcpy(p->items[0].nickname, "Player");
}
#include "../src/save_history_input.inc"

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
        assert(!iz_save_history_activate(app, root, true, step + 2));
        assert(iz_layered_settings_read(root, &settings) && settings.slot == step + 1);
        write_text(cfg_tmp, "Another interrupted write");
        assert(iz_save_history_activate(app, root, true, step + 2));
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
    assert(!iz_save_history_label(slot, "Rejected") && !iz_save_history_activate(app, root, true, 4));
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
    open_save_history(&b,app);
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
        if (!(b.history_available & (1u<<target))) {
            puts("Occupied");
            iz_save_history_free(&b.history);
            return 0;
        }
        while (b.history_target!=target) update_save_history(&b,app,grid_down);
        update_save_history(&b,app,HidNpadButton_A);
    }
    assert(b.history_job==(target?HISTORY_RESTORE:HISTORY_SNAPSHOT));
    fail_sync=!strcmp(fault,"ENOSPC");
    if (*fault && !fail_sync) skip_save_entry=fault;
    update_save_history(&b,app,0);
    puts(b.history_message);
    assert(b.history_active==1);
    iz_save_history_free(&b.history);
    return 0;
}

int main(int argc, char **argv) {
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
        assert(history_active_slot(&b, apps[0]) == 7);
        assert(history_active_slot(&b, apps[1]) == 7);
        fail_sync = true;
        assert(!iz_save_history_activate(apps[1], KAI GAME, true, 6));
        assert(history_active_slot(&b, apps[1]) == 7);
        assert(iz_save_history_activate(apps[0], KAI GAME, true, 6));
        assert(history_active_slot(&b, apps[1]) == 6);
        char bytes[128] = {0};
        FILE *f = fopen(selection, "rb");
        assert(f && fread(bytes, 1, sizeof bytes, f) > 0 && !fclose(f));
        assert(!strcmp(bytes, "/slot=6\nTranslation\nTextures\n"));
        assert(iz_modsets_binding(KAI GAME "/modsets.profiles/test") == 7);
        write_text(selection, "/slot=bad\n");
        assert(!history_active_slot(&b, apps[0]));
        assert(!iz_save_history_activate(apps[0], KAI GAME, true, 5));
        assert(!unlink(selection));
        puts("Save history: mod-bound slot read and reassignment, named preset, corrupt list and failed write passed.");
    }
    fixture(IZ OLD "/save-lfs.backups/1234567890abcdef-000/" UID);
    folders(IZ OLD "/save-lfs.backups/.pending-1234567890abcdef-000");
    folders(IZ OLD "/save-lfs.backups/random-directory");
    for (size_t i=0; i<2; ++i) {
        const char *app=apps[i];
        open_save_history(&b,app);
        assert(b.dialog==DIALOG_SAVE_HISTORY && b.history_slot==1 && b.history.count==2);
        assert(!b.history.items[0].name[0]);
        update_save_history(&b,app,grid_down);
        update_save_history(&b,app,HidNpadButton_A);
        assert(b.history_details && b.history_profiles.count==1);
        assert(!strcmp(b.history_profiles.items[0].uid, UID));
        assert(b.history_profiles.items[0].bytes==5 && b.history_profiles.items[0].files==1);
        update_save_history(&b,app,HidNpadButton_B);
        update_save_history(&b,app,HidNpadButton_L);
        assert(b.history_slot==9 && !b.history.count);
        update_save_history(&b,app,HidNpadButton_R);
        assert(b.history.count==2 && b.history_slot==1);
        update_save_history(&b,app,HidNpadButton_B);
        assert(b.dialog==DIALOG_SWITCH_SAVES && !b.history.items);
    }
    open_save_history(&b, apps[0]);
    update_save_history(&b, apps[0], HidNpadButton_Y);
    assert(b.history_menu);
    pending = true;
    update_save_history(&b, apps[0], HidNpadButton_A);
    assert(!b.history_job && b.history_message[0] && b.history.count == 2);
    pending = false;
    update_save_history(&b, apps[0], HidNpadButton_A);
    assert(b.history_job == HISTORY_SNAPSHOT);
    update_save_history(&b, apps[0], 0);
    assert(b.history.count == 3 && !b.history_job && !b.history_menu);
    assert(!strncmp(b.history.items[b.history_cursor].name, "manual-", 7));
    update_save_history(&b, apps[0], HidNpadButton_Y);
    update_save_history(&b, apps[0], HidNpadButton_A);
    assert(b.history_target==2);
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
    FILE *restored=fopen(KAI GAME "/save-lfs-2/" UID "/save.bin","rb");
    char bytes[8]={0};
    assert(restored && fread(bytes,1,sizeof bytes,restored)==5 && !fclose(restored) && !strcmp(bytes,"coins"));
    update_save_history(&b, apps[0], HidNpadButton_B);
    open_save_history(&b, apps[0]);
    update_save_history(&b, apps[0], HidNpadButton_R);
    update_save_history(&b, apps[0], HidNpadButton_Y);
    update_save_history(&b, apps[0], grid_down);
    update_save_history(&b, apps[0], HidNpadButton_A);
    update_save_history(&b, apps[0], 0);
    assert(b.history_active==2 && !b.history_menu);
    update_save_history(&b, apps[0], HidNpadButton_B);
    open_save_history(&b, apps[1]);
    assert(b.history_slot==2 && b.history_active==2);
    update_save_history(&b, apps[1], HidNpadButton_B);
    open_save_history(&b, apps[0]);
    update_save_history(&b, apps[0], HidNpadButton_Y);
    update_save_history(&b, apps[0], grid_down);
    update_save_history(&b, apps[0], grid_down);
    update_save_history(&b, apps[0], HidNpadButton_A);
    update_save_history(&b, apps[0], 0);
    assert(!b.history_menu && !strcmp(b.history.items[0].label,"Odyssey 72 coins"));
    update_save_history(&b, apps[0], HidNpadButton_A);
    assert(!strcmp(b.history_profiles.items[0].nickname, "Player"));
    update_save_history(&b, apps[0], HidNpadButton_B);
    update_save_history(&b, apps[0], HidNpadButton_B);
    assert(!iz_save_history_label(KAI GAME "/save-lfs-2", "bad\nlabel"));
    char saved_name[64];
    fail_sync=true;
    assert(!iz_save_history_label(KAI GAME "/save-lfs-2", "failed write"));
    iz_save_history_read_label(KAI GAME "/save-lfs-2", saved_name);
    assert(!strcmp(saved_name, "Odyssey 72 coins"));
    open_save_history(&b, apps[0]);
    update_save_history(&b, apps[0], HidNpadButton_Y);
    for (int i=0;i<3;++i) update_save_history(&b, apps[0], grid_down);
    update_save_history(&b, apps[0], HidNpadButton_A);
    update_save_history(&b, apps[0], 0);
    assert(!b.history_menu && strstr(b.history_message, "/BreRun/exports/0100000000001000/slot-2-"));
    char exported[512], second[512], file[600];
    assert(iz_save_history_export(KAI GAME "/save-lfs-2", b.options_game.title_id, 2, exported));
    assert(iz_save_history_export(KAI GAME "/save-lfs-2", b.options_game.title_id, 2, second));
    assert(strcmp(exported,second));
    snprintf(file, sizeof file, "%s/" UID "/save.bin",exported);
    FILE *copy=fopen(file,"rb");
    memset(bytes,0,sizeof bytes);
    assert(copy && fread(bytes,1,sizeof bytes,copy)==5 && !fclose(copy) && !strcmp(bytes,"coins"));
    fail_sync=true;
    assert(!iz_save_history_export(KAI GAME "/save-lfs-2", b.options_game.title_id, 2, second) && !second[0]);
    update_save_history(&b, apps[0], HidNpadButton_B);
    FILE *cfg = fopen(KAI GAME "/layered.cfg", "ab");
    assert(cfg && fputs("future=keep\n",cfg)>=0 && !fclose(cfg));
    fail_sync=true;
    assert(!iz_save_history_activate(apps[0], KAI GAME, true, 1));
    IzLayeredSettings retained;
    assert(iz_layered_settings_read(KAI GAME,&retained) && retained.slot==2);
    assert(iz_save_history_activate(apps[0], KAI GAME, true, 1));
    cfg=fopen(KAI GAME "/layered.cfg","rb");
    char text[1024]={0};
    assert(cfg && fread(text,1,sizeof text-1,cfg)>0 && !fclose(cfg) && strstr(text,"future=keep\n"));
    fail_sync=true;
    assert(iz_copy_save_accounts_new(KAI GAME "/save-lfs-1", KAI GAME, "save-lfs-4")==IZ_SAVE_BACKUP_ERROR);
    assert(access(KAI GAME "/save-lfs-4", F_OK) && errno==ENOENT);
    assert(access(KAI GAME "/.pending-save-lfs-4", F_OK) && errno==ENOENT);
    race_destination=KAI GAME "/save-lfs-4";
    assert(iz_copy_save_accounts_new(KAI GAME "/save-lfs-1", KAI GAME, "save-lfs-4")==IZ_SAVE_BACKUP_ERROR);
    assert(!race_destination && !rmdir(KAI GAME "/save-lfs-4"));
    open_save_history(&b, apps[0]);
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
    open_save_history(&b, apps[0]);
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
    open_save_history(&b,apps[0]);
    update_save_history(&b,apps[0],HidNpadButton_A);
    assert(!b.history_details && b.history_message[0]);
    update_save_history(&b,apps[0],HidNpadButton_B);
    puts("Save history: both installations, old alias, profiles, bounded navigation and invalid entries passed.");
}
