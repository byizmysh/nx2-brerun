#define _GNU_SOURCE
#include "settings.h"
#include "save_backup.h"
#include "save_history.h"
#include "layered/save_slot.h"
#include "install_layout.h"
#include <assert.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#include <dirent.h>
#define UID "0123456789abcdef0123456789abcdef"
static void dirs(const char *p) {
    char path[1024];assert(strlen(p)<sizeof path);strcpy(path,p);
    for(char *s=path+1;;++s) {if(*s&&*s!='/')continue;char c=*s;*s=0;assert(!mkdir(path,0777)||errno==EEXIST);*s=c;if(!c)break;}
}
static void put(const char *p,const char *s) {
    char parent[1024];strcpy(parent,p);char *end=strrchr(parent,'/');assert(end);*end=0;dirs(parent);
    FILE *f=fopen(p,"wb");assert(f&&fwrite(s,1,strlen(s),f)==strlen(s)&&!fclose(f));
}
static void same(const char *p,const char *s) {
    char b[512];FILE *f=fopen(p,"rb");assert(f);size_t n=fread(b,1,sizeof b,f);assert(!ferror(f)&&!fclose(f)&&n==strlen(s)&&!memcmp(b,s,n));
}
int main(void) {
    const char *app=KAIHEN_APP_ROOT "/nx2-brerun-test.nro";
    const uint64_t id=UINT64_C(0x0400486024dec000), mario=UINT64_C(0x0100000000010000);
    char data[704],path[1024],slot[512],backup[512];
    dirs("sdmc:/switch/nx2-brerun-test/contents");dirs("sdmc:/iz2s/modules/nx2-brerun-test/contents");
    assert(iz_game_data_path(app,id,data,sizeof data));
    assert(!strcmp(data,KAIHEN_APP_ROOT "/contents/0400486024DEC000"));
    assert(iz_game_layout_prepare(data));
    assert(iz_game_save_path(app,id,path,sizeof path));assert(strstr(path,"/saves/direct/slot-1"));
    strcat(path,"/slot_02");put(path,"Zelda progress");
    char label[IZ_SAVE_BACKUP_LABEL_SIZE];assert(iz_backup_saves(app,id,label)==IZ_SAVE_BACKUP_DONE);
    snprintf(path,sizeof path,"%s/backups/%s/slot_02",data,label);same(path,"Zelda progress");
    assert(iz_game_save_path(app,id,path,sizeof path));
    char child[1024];assert(iz_save_child_path(path,path,"slot_02",false,child,sizeof child));
    assert(!iz_save_child_path(path,path,"../escape",false,child,sizeof child));
    // Old paths are neither selected nor silently opened.
    put(KAIHEN_APP_ROOT "/nup-0400486024dec000/save/slot_02","obsolete");
    assert(iz_game_data_path(app,id,data,sizeof data)&&strstr(data,"/contents/"));
    snprintf(path,sizeof path,"%s/save/old",data);put(path,"do not merge");
    assert(!iz_game_data_path(app,id,path,sizeof path));
    snprintf(path,sizeof path,"%s/save/old",data);assert(!unlink(path));snprintf(path,sizeof path,"%s/save",data);assert(!rmdir(path));
    assert(iz_game_data_path(app,mario,data,sizeof data)&&iz_game_layout_prepare(data));
    assert(iz_layered_slot_path(data,1,slot,sizeof slot)==IZ_SLOT_NEW);
    snprintf(path,sizeof path,"%s/%s/progress",slot,UID);put(path,"Mario live");
    assert(iz_layered_slot_path(data,1,slot,sizeof slot)==IZ_SLOT_PRESENT);
    assert(iz_game_slot_backups(slot,backup,sizeof backup));assert(strstr(backup,"/backups/slot-1"));
    char inverse[512];assert(iz_game_backup_slot(backup,inverse,sizeof inverse)&&!strcmp(inverse,slot));
    assert(!iz_game_slot_backups("sdmc:/outside/slot-1",backup,sizeof backup));
    char snapshot[512];assert(iz_snapshot_layered_saves(slot,"0000000000000001",snapshot,sizeof snapshot)==IZ_SAVE_BACKUP_DONE);
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH]={{0}};strcpy(roots[0],data);
    IzSaveHistory h={0};assert(iz_save_history_list(roots,1,1,&h)&&h.count==2);
    assert(iz_save_history_set_pin(snapshot,true)&&iz_save_history_is_pinned(snapshot));
    assert(iz_save_history_set_pin(snapshot,false)&&!iz_save_history_is_pinned(snapshot));
    char retry[IZ_RESTORE_NAME_SIZE];assert(iz_copy_save_accounts_new(snapshot,data,"slot-2",true,retry)==IZ_SAVE_BACKUP_DONE);
    snprintf(path,sizeof path,"%s/saves/slot-2/%s/progress",data,UID);same(path,"Mario live");
    assert(iz_copy_save_accounts_new(snapshot,data,"slot-2",true,retry)!=IZ_SAVE_BACKUP_DONE);
    unsigned available=0;assert(iz_save_free_slots(roots,1,&available)&&!(available&(1u<<1))&&!(available&(1u<<2))&&(available&(1u<<3)));
    char returned[512];assert(iz_snapshot_returned_slot(slot,2,3,returned,sizeof returned)==IZ_SAVE_BACKUP_DONE);
    assert(iz_return_snapshot_published(slot,2,3));
    time_t latest=0;bool unconfirmed=true;assert(iz_save_latest_snapshot(roots,1,1,&latest,&unconfirmed,NULL,NULL)&&latest>0&&!unconfirmed);
    assert(iz_save_set_retention(slot,5)&&iz_save_retention(slot)==5);
    // A pending migration blocks both new and existing games.
    put(KAIHEN_APP_ROOT "/contents/" IZ_LAYOUT_PENDING,"pending");
    assert(!iz_game_data_path(app,mario,path,sizeof path));
    assert(!iz_game_data_path(app,UINT64_C(0x0100000000020000),path,sizeof path));
    assert(!iz_game_layout_prepare(data));
    assert(!unlink(KAIHEN_APP_ROOT "/contents/" IZ_LAYOUT_PENDING));
    iz_save_history_free(&h);
    puts("Unified data routes: direct save + backup, isolated slots, snapshots, pins, restore/no-clobber, returned-session seals, history, retention, old-layout refusal and migration lock passed.");
}
