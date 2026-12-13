// SPDX-License-Identifier: GPL-2.0-only
#include "game_layout.h"
#include "save_history.h"
#include "device_save.h"
#include <assert.h>
#include <stdlib.h>
#include <unistd.h>

typedef uint64_t u64;
typedef uint32_t u32, Result;
typedef uint8_t u8;
#define R_FAILED(rc) ((rc) != 0)
#define UID "00000000000000020000000000000001"
#define SLOT "/contents/04008E001F098000/saves/slot-1"
static struct { char dir[512]; } standinSaves = {SLOT};
static int locked, calls;
static void saveTake(void) { assert(!locked); locked = 1; }
static void saveGive(void) { assert(locked); locked = 0; }
static Result saveMkdir(const char *path) {
    assert(!locked && !strncmp(path, SLOT "/", strlen(SLOT)+1));
    return ++calls == 1 ? 1 : calls == 2 ? 0x402 : 0;
}
#include "allocator.inc"

static void routing(void) {
    const u64 id = UINT64_C(0x04008E001F098000);
    assert(brerun_save_kind(id,0,1,3,0,0,0,0)==3);
    assert(brerun_save_kind(id,id,1,3,0,0,0,0)==3);
    assert(brerun_save_kind(id,id,1,1,0,0,1,2)==1);
    assert(!brerun_save_kind(id,id+1,1,3,0,0,0,0));
    assert(!brerun_save_kind(id,id,1,3,0,0,1,0));
    assert(!brerun_save_kind(id,id,1,1,0,0,0,0));
    assert(!brerun_save_kind(id,id,1,3,1,0,0,0));
    assert(!brerun_save_kind(id,id,1,3,0,256,0,0));
    assert(!brerun_save_kind(id,id,0,3,0,0,0,0));
    assert(!brerun_save_kind(id,id,1,2,0,0,0,0));
    assert(!brerun_save_kind(0x0100000000010000ULL,0,1,3,0,0,0,0));
    char exact[sizeof SLOT "/device"];
    assert(!brerun_save_root(exact,sizeof exact-1,SLOT,sizeof SLOT,0,0));
    assert(!brerun_save_root(exact,sizeof exact,SLOT,sizeof SLOT-1,0,0));
    assert(brerun_save_root(exact,sizeof exact,SLOT,sizeof SLOT,0,0));
    assert(!strcmp(exact,SLOT "/device"));
    assert(saveUser(0,0)==-1 && !locked && !save_user_count);
    assert(saveUser(0,0)==8 && !strcmp(save_users[8].prefix,SLOT "/device"));
    for (unsigned i=1;i<=8;i++) assert(saveUser(i,2)==(int)i-1);
    assert(!strcmp(save_users[0].prefix,SLOT "/" UID));
    assert(saveUser(9,2)==-1 && saveUser(0,0)==8 && saveUser(1,2)==0);
    assert(save_user_count==8 && calls==10 && !locked);
}

static void write_data(const char *path, int v) {
    FILE *f=fopen(path,"wb");
    assert(f && fputc(v,f)==v && !fclose(f));
}
static void check_data(const char *tree, const char *leaf, int v) {
    char p[1024];
    assert(snprintf(p,sizeof p,"%s/%s",tree,leaf)<(int)sizeof p);
    FILE *f=fopen(p,"rb");
    assert(f && fgetc(f)==v && fgetc(f)==EOF && !ferror(f) && !fclose(f));
}
int main(void) {
    routing();
    char root[160], slot[200], shared[220], account[260], file[300], path[512], snap[512], post[512];
    snprintf(root,sizeof root,"%s/04008E001F098000",getenv("TEST_ROOT"));
    assert(iz_game_layout_prepare(root) && iz_game_slot_path(root,1,slot,sizeof slot));
    assert(!mkdir(slot,0700) && iz_device_save_tree(slot));
    assert(!iz_device_save_tree("contents/0100000000010000/saves/slot-1"));
    assert(!iz_device_save_tree("contents/04008E001F098000/saves/direct/slot-1"));
    assert(!iz_device_save_tree("contents/04008E001F09800Z/saves/slot-1"));
    snprintf(shared,sizeof shared,"%s/device",slot);
    snprintf(file,sizeof file,"%s/progress",shared);
    assert(!mkdir(shared,0700));
    write_data(file,1);
    assert(iz_snapshot_layered_saves(slot,"first",snap,sizeof snap)==IZ_SAVE_BACKUP_DONE);
    check_data(snap,"device/progress",1);
    assert(iz_copy_save_accounts_new(snap,root,"slot-2",true,NULL)==IZ_SAVE_BACKUP_DONE);
    check_data(root,"saves/slot-2/device/progress",1);
    write_data(file,2);
    snprintf(account,sizeof account,"%s/" UID,slot);
    assert(!mkdir(account,0700));
    snprintf(path,sizeof path,"%s/user",account);
    write_data(path,3);
    IzSaveProfiles profiles={0};
    assert(iz_save_history_profiles(slot,&profiles) && profiles.count==2);
    assert(profiles.items[0].bytes+profiles.items[1].bytes==2);
    iz_save_profiles_free(&profiles);
    assert(iz_snapshot_returned_slot(slot,11,22,post,sizeof post)==IZ_SAVE_BACKUP_DONE);
    assert(iz_return_snapshot_published(slot,11,22));
    assert(iz_copy_save_accounts_new(post,root,"slot-3",true,NULL)==IZ_SAVE_BACKUP_DONE);
    assert(iz_copy_save_accounts_new(post,root,"slot-2",true,NULL)!=IZ_SAVE_BACKUP_DONE);
    check_data(root,"saves/slot-2/device/progress",1);
    check_data(root,"saves/slot-3/device/progress",2);
    check_data(root,"saves/slot-3/" UID "/user",3);
    assert(iz_export_save_accounts_new(post,getenv("TEST_ROOT"),"pc")==IZ_SAVE_BACKUP_DONE);
    check_data(getenv("TEST_ROOT"),"pc/device/progress",2);
    check_data(getenv("TEST_ROOT"),"pc/" UID "/user",3);
    char tampered[600];
    snprintf(tampered,sizeof tampered,"%s/device/progress",post);
    write_data(tampered,4);
    assert(iz_copy_save_accounts_new(post,root,"slot-4",true,NULL)==IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    assert(iz_game_slot_path(root,4,path,sizeof path) && access(path,F_OK));
    check_data(slot,"device/progress",2);
    assert(!unlink(file) && !rmdir(shared) && !symlink(UID,shared));
    assert(iz_snapshot_layered_saves(slot,"symlink",snap,sizeof snap)==IZ_SAVE_BACKUP_ERROR);
    assert(!unlink(shared));
    write_data(shared,7);
    assert(iz_snapshot_layered_saves(slot,"invalid",snap,sizeof snap)==IZ_SAVE_BACKUP_ERROR);
    check_data(slot,UID "/user",3);
    return 0;
}
