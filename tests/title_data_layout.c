#include "settings.h"
#include "save_history.h"
#include "install_layout.h"
#include "layered/launch_recovery.c"
#include <assert.h>
#define ID UINT64_C(0x0100abcd00001000)
#define OLD KAIHEN_APP_ROOT "/nsz-0100abcd00001000"
#define NEW KAIHEN_APP_ROOT "/contents/0100ABCD00001000"
static void folders(const char *path) {
    char buf[768]; assert(strlen(path)<sizeof buf); strcpy(buf,path);
    for (char *p=buf+1;;++p) {
        if (*p && *p!='/') continue;
        char c=*p; *p=0; assert(!mkdir(buf,0700) || errno==EEXIST); *p=c;
        if(!c) break;
    }
}
static void put(const char *path, const char *text) {
    char dir[768]; strcpy(dir,path); *strrchr(dir,'/')=0; folders(dir);
    FILE *f=fopen(path,"wb"); assert(f && fwrite(text,1,strlen(text),f)==strlen(text) && !fclose(f));
}
int main(void) {
    char out[704], roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH]; size_t count;
    folders("sdmc:"); assert(iz_app_data_prepare(NULL));
    assert(iz_switch1_layered_location(NULL,ID,out,sizeof out) && !strcmp(out,NEW));
    assert(iz_game_data_path(NULL,ID,out,sizeof out) && !strcmp(out,NEW));
    assert(iz_game_save_path(NULL,ID,out,sizeof out) && !strcmp(out,NEW "/save"));
    IzGameSettings cfg=iz_default_game_settings(ID,true); cfg.room=768;
    assert(iz_save_game_settings(NULL,ID,true,&cfg));
    assert(iz_load_game_settings(NULL,ID,true).room==768);
    // An earlier actual save outranks an empty new settings/inbox directory.
    put(OLD "/save-lfs-1/user/progress","old progress");
    assert(iz_switch1_layered_location(NULL,ID,out,sizeof out) && !strcmp(out,OLD));
    put(NEW "/save-lfs-2/user/progress","new progress");
    assert(iz_switch1_layered_location(NULL,ID,out,sizeof out) && !strcmp(out,NEW));
    assert(iz_save_history_roots(NULL,ID,true,roots,&count) && count==2);
    assert(!strcmp(roots[0],NEW) && !strcmp(roots[1],OLD));
    // Recovery receipts recognize the new folder while binding the exact title.
    char data[DIR_CAP];
    assert(data_dir(NEW "/save-lfs-2",ID,NULL,data) && !strcmp(data,NEW));
    assert(!data_dir(NEW "/save-lfs-2",ID+0x1000,NULL,data));
    assert(!data_dir(NEW "/save-lfs-20",ID,NULL,data));
    assert(data_dir(OLD "/save-lfs-1",ID,NULL,data));
    folders(KAIHEN_APP_ROOT "/other/0100ABCD00001000");
    assert(!data_dir(KAIHEN_APP_ROOT "/other/0100ABCD00001000/save-lfs-1",ID,NULL,data));
    // The old two-tree identity and test/stable isolation still hold.
    put("sdmc:/switch/nx2-brerun/contents/0400000000001000/save/user/file","stable");
    assert(iz_game_data_path(NULL,UINT64_C(0x0400000000001000),out,sizeof out));
    assert(!strcmp(out,KAIHEN_APP_ROOT "/contents/0400000000001000"));
    IzTitleDataCandidates candidates;
    assert(iz_title_data_candidates(NULL,ID,"nsz-","-layeredfs",true,&candidates));
    assert(candidates.count==6 && candidates.primary_count==3 && !strcmp(candidates.paths[0],NEW));
    for(size_t i=0;i<candidates.count;++i) assert(strstr(candidates.paths[i],"/nx2-brerun-test/"));
    // Redirected parent folders must not produce trusted recovery paths.
    assert(!rename(KAIHEN_APP_ROOT "/contents",KAIHEN_APP_ROOT "/held"));
    assert(!symlink("held",KAIHEN_APP_ROOT "/contents"));
    assert(!data_dir(NEW "/save-lfs-2",ID,NULL,data));
    assert(!iz_app_data_prepare(NULL));
    puts("Canonical TitleID routes, settings, old-save precedence, history, recovery identity, symlink refusal and isolated test data passed.");
}
