#include <stdatomic.h>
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
#define GAME "/contents/0100000000001000"
#define STAGE "sdmc:/nx2-brerun/native-switch/0100000000001000-0011223344556677"
#define TID UINT64_C(0x0100000000001000)
typedef uint64_t u64;
enum { HidNpadButton_B=1, HidNpadButton_X=2, HidNpadButton_Y=4, HidNpadButton_R=8, HidNpadButton_ZL=16, HidNpadButton_A=32, DIALOG_OPTIONS=1, DIALOG_STORAGE=2 };
typedef struct {
    IzStorageReport storage;
    BrFileReview *storage_review;
    bool options_from_layered, storage_scan;
    const char *storage_app;
    char storage_source[512], storage_import[512], storage_target[256];
    bool storage_verifying, storage_confirm, storage_pending;
    enum {STORAGE_VERIFY,STORAGE_CLEAN,STORAGE_UNDO,STORAGE_SCAN} storage_action;
    IzKitCheck storage_check;
    atomic_bool storage_cancel;
    int dialog;
    struct { char path[512]; } layered;
    struct { bool switch1; uint64_t title_id; char name[512]; bool collection; } options_game;
} Browser;
static bool join_path(char out[512],const char *base,const char *name) {
    return snprintf(out,512,"%s/%s",base,name)<512;
}
static const char *view_path(Browser *b) { (void)b; return "sdmc:/games"; }
static bool iz_switch1_import_member(const char *file,uint64_t m,char dir[512],uint64_t *id,unsigned char *flags) {
    assert(!m && !flags);
    assert(!strcmp(file,"sdmc:/games/src.nsz.00")); strcpy(dir,"sdmc:/import"); *id=TID; return true;
}
static bool iz_layered_switch_kit_location(const char *s,uint64_t t,char p[256]) {
    assert(t==TID && !strcmp(s,"sdmc:/import")); strcpy(p,STAGE); return true;
}
static bool pending;
static bool iz_storage_cleanup_pending(const char *target,uint64_t id) { assert(id==TID && !strcmp(target,STAGE)); return pending; }
static void storage_measure(Browser *b);
static void storage_begin_worker(Browser *b) {
    if (b->storage_action==STORAGE_SCAN) { storage_measure(b); b->storage_scan=false; }
    else b->storage_verifying=true;
}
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
static void version_sizes(void) {
    #define TIT2 UINT64_C(0x0400486024dec000)
    #define GAMES "sdmc:/nx2-brerun/games/"
    #define GAME2 GAMES "0400486024dec000"
    #define DIGEST "11223344556677889900aabbccddeeff11223344556677889900aabbccddeeff"
    #define REV1 GAME2 "-" DIGEST
    #define REV2 GAMES "0400486024DEC000-00000000000000000000000000000000000000000000000000000000000000AB"
    const char *source="sdmc:/games/oz.nup";
    put(source,"file");
    put(GAME2 "/exefs/main","abc");
    put(REV1 "/romfs.bin/00","12345");
    put(REV1 "/romfs.bin/01","678");
    put(REV2 "/romfs.bin","abcd");
    put(REV1 ".tmp/romfs.bin","ignore");
    put(GAME2 "-abcd/romfs.bin","ignore");
    put(GAME2 "-000000000000000000000000000000000000000000000000000000000000000Z/asset","ignore");
    put(GAMES "0400486024ded000-" DIGEST "/romfs.bin","ignore");
    IzStorageReport r;
    iz_storage_inspect(KAI "/loader.nro",TIT2,false,source,NULL,&r);
    const IzStorageUsage *copies=&r.groups[IZ_STORAGE_PREPARED];
    assert(!copies->incomplete && copies->bytes==15 && copies->files==4);
    assert(!r.groups[IZ_STORAGE_CACHE].incomplete && !r.groups[IZ_STORAGE_CACHE].bytes);
    put(KAI "/contents/0400486024DEC000/cache/0001/x","123");
    iz_storage_inspect(KAI "/loader.nro",TIT2,false,source,NULL,&r);
    assert(!r.groups[IZ_STORAGE_CACHE].incomplete && r.groups[IZ_STORAGE_CACHE].bytes==3);
    assert(!r.groups[IZ_STORAGE_LIVE].bytes);
    // A prepared folder selected directly is already under Selected game files.
    iz_storage_inspect(KAI "/loader.nro",TIT2,false,REV1 "/",NULL,&r);
    assert(r.groups[IZ_STORAGE_SOURCE].bytes==8 && copies->bytes==7 && copies->files==2);
    iz_storage_inspect(KAI "/loader.nro",TIT2,false,GAME2,NULL,&r);
    assert(r.groups[IZ_STORAGE_SOURCE].bytes==3 && copies->bytes==12 && copies->files==3);
    iz_storage_inspect(KAI "/loader.nro",TID,true,STAGE,NULL,&r);
    assert(r.groups[IZ_STORAGE_SOURCE].bytes==3 && !copies->bytes && !copies->files);
    assert(!symlink(REV1,GAME2 "-00000000000000000000000000000000000000000000000000000000000000ff"));
    iz_storage_inspect(KAI "/loader.nro",TIT2,false,source,NULL,&r);
    assert(copies->incomplete && copies->bytes==15);
    puts("PASS versioned and unversioned copies, mixed case, split RomFS, invalid names, links and no double count");
}
int main(void) {
    put("sdmc:/games/src.nsz.00","ab");
    put("sdmc:/games/src.nsz.01","cde");
    put("sdmc:/import/exefs/main","abc");
    put(STAGE "/exefs/main", "abc");
    put(KAI GAME "/mods/aa","1234");
    put(IZ GAME "/mods/m/files","12345");
    put(IZ GAME "/saves/slot-2/user/data","save");
    put(KAI GAME "/cache/0000/one","abc");
    put(IZ GAME "/cache/000a/sub/two","defg");
    put(IZ "/contents/0100000000002000/cache/0000/other","unrelated");
    put(KAI GAME "/backups/slot-2/gen/user/data","backup");
    put("sdmc:/BreRun/exports/0100000000001000/slot/a","copy");
    Browser b={.options_game={true,TID,"src.nsz.00",false}};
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
    const uint64_t sizes[]={5,0,0,3,3,9,4,6,4,7};
    _Static_assert(sizeof sizes / sizeof *sizes == IZ_STORAGE_GROUPS, "Each group needs a fixture");
    assert(r.free_known && r.available);
    for (size_t i=0;i<IZ_STORAGE_GROUPS;++i) assert(!r.groups[i].incomplete && r.groups[i].bytes==sizes[i]);
    assert(r.groups[IZ_STORAGE_CACHE].files==2 && r.groups[IZ_STORAGE_LIVE].files==1);
    assert(!symlink("missing",KAI GAME "/cache/0001"));
    assert(!symlink("missing",IZ GAME "/mods/broken"));
    put("sdmc:/games/src.nsz.04","extra");
    iz_storage_inspect(IZ "/loader.nro",TID,true,"sdmc:/games/src.nsz.00",NULL,&r);
    assert(r.groups[IZ_STORAGE_SOURCE].incomplete && r.groups[IZ_STORAGE_MODS].incomplete);
    assert(r.groups[IZ_STORAGE_SOURCE].bytes==10 && r.groups[IZ_STORAGE_MODS].bytes==9);
    assert(r.groups[IZ_STORAGE_CACHE].incomplete && r.groups[IZ_STORAGE_CACHE].bytes==7);
    assert(!r.groups[IZ_STORAGE_LIVE].incomplete && r.groups[IZ_STORAGE_LIVE].bytes==4);
    atomic_store(&b.storage_cancel,true);
    storage_measure(&b);
    assert(b.storage.groups[IZ_STORAGE_SOURCE].incomplete && !b.storage.groups[IZ_STORAGE_SOURCE].bytes);
    assert(b.storage.groups[IZ_STORAGE_CACHE].incomplete && !b.storage.groups[IZ_STORAGE_CACHE].bytes);
    version_sizes();
    puts("Storage: both SD layouts, split sources, imports, prepared copies, mods, live saves, backups, exports and separate game caches passed.");
}
