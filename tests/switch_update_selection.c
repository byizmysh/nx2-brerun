#include "nsz_import.h"
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static bool fail_sync, fail_publish;
int __real_fsync(int);
int __wrap_fsync(int fd) { if (fail_sync) { errno=ENOSPC; return -1; } return __real_fsync(fd); }
int __real_rename(const char*,const char*);
int __wrap_rename(const char *a,const char *b) {
    if (fail_publish && strstr(a,".update.cfg.tmp")) { errno=EIO; return -1; }
    return __real_rename(a,b);
}
static void put(const char *p,const void *data,size_t n) {
    FILE *f=fopen(p,"wb"); assert(f); assert(fwrite(data,1,n,f)==n); assert(!fclose(f));
}
static void identity(const char *path,unsigned char id[IZ_IMPORT_ID_SIZE]) {
    IzSwitchArchive a; assert(iz_archive_open(&a,path)); assert(iz_nsz_source_id(&a,id,NULL)); iz_archive_close(&a);
}
static void publish(const char *folder,const unsigned char *base,const unsigned char *update) {
    assert(!mkdir(folder,0700)); char p[600]; unsigned char recorded[IZ_IMPORT_ID_SIZE+1];
    memcpy(recorded,base,IZ_IMPORT_ID_SIZE);recorded[IZ_IMPORT_ID_SIZE]=1;
    snprintf(p,sizeof p,"%s/source.id",folder); put(p,recorded,sizeof recorded);
    if(update){snprintf(p,sizeof p,"%s/update.id",folder);put(p,update,IZ_IMPORT_ID_SIZE);}
}
static void exercise_versions(const char *source, const char *update) {
    char cfg[128],previous[160],temporary[160];
    snprintf(cfg,sizeof cfg,"%s.update.cfg",source);
    snprintf(previous,sizeof previous,"%s.previous",cfg);
    snprintf(temporary,sizeof temporary,"%s.tmp",cfg);
    char payload[64]="PFS0 synthetic base", path[512], updated[512], plain[512];
    put(source,payload,sizeof payload); payload[19]='U'; put(update,payload,sizeof payload);
    bool enabled=false,ready=false;
    assert(iz_archive_updates_enabled(source,&enabled)&&enabled);
    assert(iz_archive_find_update(source,path)==1&&!strcmp(path,update));
    unsigned char base[IZ_IMPORT_ID_SIZE],patch[IZ_IMPORT_ID_SIZE];identity(source,base);identity(update,patch);
    assert(iz_nsz_import_folder(source,base,patch,updated,sizeof updated,&ready,NULL)&&!ready);
    publish(updated,base,patch);
    assert(iz_nsz_cache_ready(source,path,sizeof path,NULL)&&!strcmp(path,updated));
    assert(iz_archive_set_updates_enabled(source,false));
    assert(iz_archive_updates_enabled(source,&enabled)&&!enabled);
    assert(!iz_archive_find_update(source,path)&&!*path);
    assert(iz_archive_find_update_source(source,path)==1&&!strcmp(path,update));
    assert(!iz_nsz_cache_ready(source,path,sizeof path,NULL));
    assert(iz_nsz_import_folder(source,base,NULL,plain,sizeof plain,&ready,NULL)&&!ready&&strcmp(plain,updated));
    publish(plain,base,NULL);
    assert(iz_nsz_cache_ready(source,path,sizeof path,NULL)&&!strcmp(path,plain));
    fail_sync=true;assert(!iz_archive_set_updates_enabled(source,true));fail_sync=false;
    assert(iz_archive_updates_enabled(source,&enabled)&&!enabled);
    fail_publish=true;assert(!iz_archive_set_updates_enabled(source,true));fail_publish=false;
    assert(iz_archive_updates_enabled(source,&enabled)&&!enabled);
    assert(!rename(cfg,previous));
    put(temporary,"cut",3);
    assert(iz_nsz_cache_ready(source,path,sizeof path,NULL)&&!strcmp(path,plain));
    assert(iz_archive_set_updates_enabled(source,true));
    assert(iz_nsz_cache_ready(source,path,sizeof path,NULL)&&!strcmp(path,updated));
    put(cfg,"bad",3);
    assert(!iz_archive_updates_enabled(source,&enabled));
    assert(iz_archive_find_update(source,path)==-1 && !iz_nsz_cache_ready(source,path,sizeof path,NULL));
    assert(iz_archive_set_updates_enabled(source,true));
    assert(iz_nsz_cache_ready(source,path,sizeof path,NULL)&&!strcmp(path,updated));
    unsigned char check[IZ_IMPORT_ID_SIZE];identity(source,check);assert(!memcmp(check,base,sizeof check));
    identity(update,check);assert(!memcmp(check,patch,sizeof check));
}

static void discover_packages(void) {
    // Use the layouts seen on the SD card, with synthetic file contents.
    const char *root="sdmc:/Games/Switch1";
    assert(!mkdir("sdmc:",0700) && !mkdir("sdmc:/Games",0700) && !mkdir(root,0700));
    assert(!mkdir("sdmc:/Games/Switch1/.packages",0700));
    assert(!mkdir("sdmc:/Games/Switch1/.packages/Super Mario Odyssey",0700));
    const char *game="sdmc:/Games/Switch1/Super Mario Odyssey [0100000000010000][v0] (5.23 GB).nsz";
    const char *patch="sdmc:/Games/Switch1/.packages/Super Mario Odyssey/Super Mario Odyssey [0100000000010800][v393216] (0.38 GB).nsz";
    char path[512], named[512];
    bool enabled=true;
    put(game,"BASE",4);
    put("sdmc:/Games/Switch1/.packages/Super Mario Odyssey/Other [0100000000020800].nsz","x",1);
    put("sdmc:/Games/Switch1/.packages/DLC [0100000000011001].nsp","x",1);
    assert(!iz_archive_find_update_source(game,path) && !*path);
    put(patch,"PATCH",5);
    assert(iz_archive_find_update_source(game,path)==1 && !strcmp(path,patch));
    assert(iz_archive_updates_enabled(game,&enabled) && enabled);
    assert(iz_archive_find_update(game,path)==1 && !strcmp(path,patch));
    assert(iz_archive_set_updates_enabled(game,true));
    assert(iz_archive_updates_enabled(game,&enabled) && enabled);
    assert(iz_archive_find_update(game,path)==1 && !strcmp(path,patch));
    assert(iz_archive_set_updates_enabled(game,false));
    assert(!iz_archive_find_update(game,path) && !*path);
    assert(iz_archive_find_update_source(game,path)==1 && !strcmp(path,patch));
    assert(iz_archive_set_updates_enabled(game,true));
    snprintf(named,sizeof named,"%s.update.nsp",game);
    put(named,"EXPLICIT",8);
    assert(iz_archive_find_update(game,path)==1 && !strcmp(path,named));

    const char *base="sdmc:/Games/Switch1/Patapon 1 plus 2 Replay [01006DC020DB8000][v0].nsz";
    const char *sibling="sdmc:/Games/Switch1/Patapon 1 plus 2 Replay [01006dc020db8800][v458752].nsp";
    exercise_versions(base,sibling);
    put("sdmc:/Games/Switch1/Other [01006DC020DB8800][v1].nsz","x",1);
    IzUpdateList list;
    assert(iz_archive_updates(base,&list) && list.count==2 && list.active==1);
    assert(list.rows[0].enabled && list.rows[1].enabled && list.rows[0].revision_hint==458752);
    assert(iz_archive_find_update_source(base,path)==1 && !strcmp(path,sibling));
    assert(iz_archive_toggle_update(base,&list,0,false));
    assert(iz_archive_find_update(base,path)==1 && strstr(path,"[v1]"));
    assert(iz_archive_updates(base,&list) && list.active==2 && !list.rows[0].enabled);
    assert(iz_archive_toggle_update(base,&list,1,false));
    assert(!iz_archive_find_update(base,path) && iz_archive_updates_enabled(base,&enabled) && !enabled);
    assert(iz_archive_updates(base,&list) && !list.active);
    assert(iz_archive_toggle_update(base,&list,0,false));
    assert(iz_archive_find_update(base,path)==1 && !strcmp(path,sibling));
    put("sdmc:/Games/Switch1/.packages/New [01006DC020DB8800][v999999].nsp","x",1);
    assert(iz_archive_updates(base,&list) && list.count==3 && list.rows[0].enabled &&
           list.rows[1].enabled && !list.rows[2].enabled);
    assert(iz_archive_toggle_update(base,&list,1,true));
    assert(iz_archive_updates(base,&list) && list.active==2 && !list.rows[0].enabled && !list.rows[2].enabled);
    assert(iz_archive_find_update(base,path)==1 && !strcmp(path,sibling));
    fail_publish=true;assert(!iz_archive_toggle_update(base,&list,2,true));fail_publish=false;
    assert(iz_archive_find_update(base,path)==1 && !strcmp(path,sibling));
    assert(!unlink("sdmc:/Games/Switch1/.packages/New [01006DC020DB8800][v999999].nsp"));
    assert(iz_archive_set_updates_enabled(base,false) && !iz_archive_find_update(base,path));
    assert(iz_archive_find_update_source("sdmc:/Games/Switch1/Patapon 1 plus 2 Replay.nsz",path)==0);
    assert(iz_archive_find_update_source("sdmc:/Games/Switch1/Game [04006DC020DB8000].nsp",path)==0);
    assert(iz_archive_find_update_source("sdmc:/Games/Switch1/Game [01006DC020DB8000].xci",path)==1 && !strcmp(path,sibling));

    const char *split="sdmc:/Games/Switch1/Game [0100698009C6E000].nsz/Game [0100698009C6E000].nsz.001";
    const char *part="sdmc:/Games/Switch1/.packages/Game [0100698009C6E800][v123].nsz.001";
    assert(!mkdir("sdmc:/Games/Switch1/Game [0100698009C6E000].nsz",0700));
    put(split,"BASE",4);
    put("sdmc:/Games/Switch1/.packages/Game [0100698009C6E800][v123].nsz.002","PART2",5);
    assert(iz_archive_find_update_source(split,path)<0 && !*path);
    put(part,"PART1",5);
    assert(iz_archive_find_update_source(split,path)==1 && !strcmp(path,part));
    assert(iz_archive_set_updates_enabled(split,true));
    assert(iz_archive_find_update(split,path)==1 && !strcmp(path,part));

    assert(!mkdir("sdmc:/nx2-brerun",0700) && !mkdir("sdmc:/nx2-brerun/games",0700));
    assert(!mkdir("sdmc:/Games/Switch1/.packages/Balatro",0700));
    const char *elsewhere="sdmc:/nx2-brerun/games/Balatro [0100CD801CE5E000][v0] (0.08 GB).nsz";
    const char *shared="sdmc:/Games/Switch1/.packages/Balatro/Balatro [0100CD801CE5E800][v851968] (0.08 GB).nsz";
    put(elsewhere,"BASE",4); put(shared,"PATCH",5);
    assert(iz_archive_find_update_source(elsewhere,path)==1 && !strcmp(path,shared));
    assert(iz_archive_find_update(elsewhere,path)==1 && !strcmp(path,shared));
    assert(iz_archive_set_updates_enabled(elsewhere,true));
    assert(iz_archive_find_update(elsewhere,path)==1 && !strcmp(path,shared));
    puts("Exact patch IDs, default-on hidden packages and explicit opt-out, mixed archives, split groups, ambiguous revisions, DLC exclusion and shared library passed.");
}

int main(void) {
    bool enabled=false;
    assert(!mkdir("games",0700));
    discover_packages();
    exercise_versions("games/title.nsp","games/title.nsp.update.nsp");
    exercise_versions("games/title.nsz","games/title.nsz.update.nsz");
    char payload[64]="PFS0 synthetic base", path[512];
    // All parts share a preference; an existing update with a missing first part is ignored only when disabled.
    put("games/split.nsz.00",payload,32);put("games/split.nsz.01",payload+32,32);
    put("games/split.nsz.update.nsz.02",payload,32);
    assert(iz_archive_find_update("games/split.nsz.00",path)==-1);
    assert(iz_archive_set_updates_enabled("games/split.nsz.00",false));
    assert(!iz_archive_find_update("games/split.nsz.01",path));
    assert(iz_archive_updates_enabled("games/another.nsp",&enabled)&&enabled);
    put("games/compact.nsz",payload,sizeof payload);
    put("games/compact.nsz.update.nsp",payload,sizeof payload);
    assert(iz_archive_find_update("games/compact.nsz",path)==1 && !strcmp(path,"games/compact.nsz.update.nsp"));
    assert(iz_archive_set_updates_enabled("games/bundled.xci",false));
    put("games/bundled.xci.update.nsp",payload,sizeof payload);
    assert(!iz_archive_find_update("games/bundled.xci",path));
    const char legacy[]="BreRun adjacent update v1\nEnabled: 0\n";
    put("games/compact.nsz.update.cfg",legacy,sizeof legacy-1);
    assert(!iz_archive_find_update("games/compact.nsz",path));
    IzUpdateList list;
    assert(iz_archive_updates("games/compact.nsz",&list) && list.count==1 && !list.active);
    assert(iz_archive_toggle_update("games/compact.nsz",&list,0,false));
    assert(iz_archive_find_update("games/compact.nsz",path)==1);
    assert(!iz_archive_set_updates_enabled("games/bundled.nup",false));
    const uint64_t first=UINT64_C(0x0100000000010000), second=UINT64_C(0x0100000000020000);
    const char *card="games/Collection [0100000000010000].xci";
    const char *one="games/One [0100000000010800][v65536].nsp";
    const char *two="games/Two [0100000000020800][v131072].nsp";
    unsigned char image[512]={0};
    memcpy(image+0x100,"HEAD",4);
    put(card,image,sizeof image);
    put(one,payload,64); put(two,payload,64);
    put("games/Collection [0100000000010000].xci.update.nsp",payload,64);
    assert(iz_archive_resolve_for(card,first,path,false,&enabled)==1 && enabled && !strcmp(path,one));
    assert(iz_archive_resolve_for(card,second,path,false,&enabled)==1 && enabled && !strcmp(path,two));
    assert(iz_archive_updates_for(card,second,&list) && list.count==1 && list.member==second);
    assert(iz_archive_toggle_update(card,&list,0,false));
    assert(iz_archive_resolve_for(card,first,path,false,&enabled)==1 && enabled && !strcmp(path,one));
    assert(iz_archive_resolve_for(card,second,path,false,&enabled)==0 && !enabled && !*path);
    assert(iz_archive_resolve_for(card,second,path,true,&enabled)==1 && !enabled && !strcmp(path,two));
    assert(!iz_archive_updates_for(card,first|0x800,&list));
    assert(!iz_archive_updates_for(one,first,&list));
    assert(iz_archive_updates_for(card,first,&list) && iz_archive_toggle_update(card,&list,0,false));
    unsigned char id[IZ_IMPORT_ID_SIZE];
    char updated[512],plain[512];
    bool ready=false;
    identity(card,id);iz_nsz_scope_id(id,first);
    assert(iz_nsz_import_folder(card,id,NULL,plain,sizeof plain,&ready,NULL) && !ready);
    publish(plain,id,NULL);
    assert(iz_nsz_member_ready(card,first,path,sizeof path,NULL) && !strcmp(path,plain));
    assert(!iz_nsz_member_ready(card,second,path,sizeof path,NULL));
    identity(card,id);iz_nsz_scope_id(id,second);
    assert(iz_nsz_import_folder(card,id,NULL,updated,sizeof updated,&ready,NULL) && !ready && strcmp(plain,updated));
    publish(updated,id,NULL);
    assert(iz_nsz_member_ready(card,second,path,sizeof path,NULL) && !strcmp(path,updated));
    assert(iz_nsz_member_ready(card,first,path,sizeof path,NULL) && !strcmp(path,plain));
    puts("XCI collection: isolated update toggles, ambiguous sidecar ignored, separate import caches passed.");
    puts("Adjacent updates: default-on, real cache selection between preserved base/update imports, split names, sync/publish faults, interrupted preference recovery, corruption and unchanged source files passed.");
}
