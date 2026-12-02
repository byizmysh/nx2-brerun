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
    char history_message[180];
    struct { uint64_t title_id; bool switch1; } options_game;
    int dialog;
} Browser;
bool iz_layered_settings_read(const char *dir, IzLayeredSettings *s) {
    (void)dir;
    *s = (IzLayeredSettings){.slot=1};
    return true;
}
static bool pending;
int lfs_in_place(void) { return pending; }
int lfs_language_pending(void) { return false; }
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
    update_save_history(&b, apps[0], HidNpadButton_B);
    assert(!symlink("/missing", KAI GAME "/save-lfs-1/" UID "/broken"));
    open_save_history(&b,apps[0]);
    update_save_history(&b,apps[0],HidNpadButton_A);
    assert(!b.history_details && b.history_message[0]);
    update_save_history(&b,apps[0],HidNpadButton_B);
    puts("Save history: both installations, old alias, profiles, bounded navigation and invalid entries passed.");
}
