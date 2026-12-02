#include "storage.h"
#include "storage_verify.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define KAI "sdmc:/switch/nx2-brerun"
#define IZ "sdmc:/iz2s/modules/nx2-brerun"
#define GAME "/nsz-0100000000001000-layeredfs"
#define STAGE "sdmc:/nx2-brerun/native-switch/0100000000001000-0011223344556677"
#define TID UINT64_C(0x0100000000001000)
typedef uint64_t u64;
enum { HidNpadButton_B=1, HidNpadButton_X=2, HidNpadButton_Y=4, HidNpadButton_R=8, HidNpadButton_ZL=16, HidNpadButton_A=32, DIALOG_OPTIONS=1, DIALOG_STORAGE=2 };
typedef struct {
    IzStorageReport storage;
    bool options_from_layered, storage_scan;
    char storage_source[512], storage_import[512], storage_target[256];
    bool storage_verifying, storage_confirm, storage_pending;
    enum {STORAGE_VERIFY,STORAGE_CLEAN,STORAGE_UNDO} storage_action;
    IzKitCheck storage_check;
    int dialog;
    struct { char path[512]; } layered;
    struct { bool switch1; uint64_t title_id; char name[512]; } options_game;
} Browser;
static bool join_path(char out[512],const char *base,const char *name) {
    return snprintf(out,512,"%s/%s",base,name)<512;
}
static const char *view_path(Browser *b) { (void)b; return "sdmc:/games"; }
static bool iz_switch1_import(const char *file,char dir[512],uint64_t *id) {
    assert(!strcmp(file,"sdmc:/games/src.nsz.00")); strcpy(dir,"sdmc:/import"); *id=TID; return true;
}
static bool iz_layered_switch_kit_location(const char *s,uint64_t t,char p[256]) {
    assert(t==TID && !strcmp(s,"sdmc:/import")); strcpy(p,STAGE); return true;
}
static bool pending;
static bool iz_storage_cleanup_pending(const char *target,uint64_t id) { assert(id==TID && !strcmp(target,STAGE)); return pending; }
static void storage_begin_worker(Browser *b) { b->storage_verifying=true; }
static bool storage_worker_update(Browser *b,u64 keys) { (void)keys; b->storage_verifying=false; return true; }
#include "../src/storage_input.inc"
static void put(const char *file, const char *content) {
    char dir[512];
    assert(strlen(file)<sizeof dir);
    strcpy(dir,file);
    for (char *p=dir; *p; ++p) {
        if (*p!='/') continue;
        *p=0; assert(!mkdir(dir,0700) || errno==EEXIST); *p='/';
    }
    FILE *f=fopen(file,"wb");
    size_t n=strlen(content);
    assert(f && fwrite(content,1,n,f)==n && !fclose(f));
}
int main(void) {
    put("sdmc:/games/src.nsz.00","ab");
    put("sdmc:/games/src.nsz.01","cde");
    put("sdmc:/import/exefs/main","abc");
    put(STAGE "/exefs/main", "abc");
    put(KAI GAME "/mods/aa","1234");
    put(IZ GAME "/modsets/m/files","12345");
    put(IZ GAME "/save-lfs-2/user/data","save");
    put(KAI GAME "/save-lfs-2.backups/gen/user/data","backup");
    put("sdmc:/BreRun/exports/0100000000001000/slot/a","copy");
    Browser b={.options_game={true,TID,"src.nsz.00"}};
    open_storage(&b);
    assert(b.dialog==DIALOG_STORAGE && b.storage_scan);
    assert(update_storage(&b,KAI "/loader.nro",0) && !b.storage_scan);
    update_storage(&b,KAI "/loader.nro",HidNpadButton_Y);
    assert(b.storage_verifying);
    update_storage(&b,KAI "/loader.nro",0);
    assert(!b.storage_verifying);
    assert(update_storage(&b,KAI,HidNpadButton_R) && b.storage_confirm && !b.storage_verifying);
    assert(update_storage(&b,KAI,HidNpadButton_B) && !b.storage_confirm && b.dialog==DIALOG_STORAGE);
    assert(update_storage(&b,KAI,HidNpadButton_R) && update_storage(&b,KAI,HidNpadButton_A));
    assert(b.storage_action==STORAGE_CLEAN && b.storage_verifying);
    update_storage(&b,KAI,0); pending=true;
    update_storage(&b,KAI,HidNpadButton_X); update_storage(&b,KAI,0);
    assert(b.storage_pending && update_storage(&b,KAI,HidNpadButton_ZL));
    assert(b.storage_action==STORAGE_UNDO && update_storage(&b,KAI,HidNpadButton_B));
    pending=false;
    assert(b.storage.groups[IZ_STORAGE_SOURCE].bytes==5 && b.storage.groups[IZ_STORAGE_IMPORT].bytes==3);
    update_storage(&b,KAI "/loader.nro",HidNpadButton_X);
    assert(b.storage_scan);
    update_storage(&b,KAI "/loader.nro",0);
    update_storage(&b,KAI "/loader.nro",HidNpadButton_B);
    assert(b.dialog==DIALOG_OPTIONS);
    IzStorageReport r;
    iz_storage_inspect(KAI "/loader.nro",TID,true,"sdmc:/games/src.nsz.00","sdmc:/import",&r);
    const uint64_t sizes[]={5,3,3,9,4,6,4};
    assert(r.free_known && r.available);
    for (size_t i=0;i<IZ_STORAGE_GROUPS;++i) assert(!r.groups[i].incomplete && r.groups[i].bytes==sizes[i]);
    assert(!symlink("missing",IZ GAME "/mods"));
    put("sdmc:/games/src.nsz.04","extra");
    iz_storage_inspect(IZ "/loader.nro",TID,true,"sdmc:/games/src.nsz.00",NULL,&r);
    assert(r.groups[IZ_STORAGE_SOURCE].incomplete && r.groups[IZ_STORAGE_MODS].incomplete);
    assert(r.groups[IZ_STORAGE_SOURCE].bytes==10 && r.groups[IZ_STORAGE_MODS].bytes==9);
    puts("Storage: both SD layouts, split sources, imports, prepared copies, mods, live saves, backups and exports passed.");
}
