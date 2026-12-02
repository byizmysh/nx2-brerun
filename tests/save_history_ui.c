#include "save_history.h"
#include "save_history_menu.h"
#include "save_backup.h"
#include "settings.h"
#include "layered/bridge.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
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
static const char *race_destination;
int __real_fsync(int fd);
int __wrap_fsync(int fd) {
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

int main(void) {
    Browser b = {.options_game={UINT64_C(0x010000000000100a),true}};
    const char *apps[] = {KAI "/launcher.nro", IZ "/launcher.nro"};
    fixture(KAI GAME "/save-lfs-1/" UID);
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
