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
int main(void) {
    assert(!mkdir("games",0700));
    const char *source="games/title.nsp", *update="games/title.nsp.update.nsp";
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
    assert(!rename("games/title.nsp.update.cfg","games/title.nsp.update.cfg.previous"));
    put("games/title.nsp.update.cfg.tmp","cut",3);
    assert(iz_nsz_cache_ready(source,path,sizeof path,NULL)&&!strcmp(path,plain));
    assert(iz_archive_set_updates_enabled(source,true));
    assert(iz_nsz_cache_ready(source,path,sizeof path,NULL)&&!strcmp(path,updated));
    put("games/title.nsp.update.cfg","bad",3);
    assert(!iz_archive_updates_enabled(source,&enabled));
    assert(iz_archive_find_update(source,path)==-1 && !iz_nsz_cache_ready(source,path,sizeof path,NULL));
    assert(iz_archive_set_updates_enabled(source,true));
    assert(iz_nsz_cache_ready(source,path,sizeof path,NULL)&&!strcmp(path,updated));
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
    assert(!iz_archive_set_updates_enabled("games/bundled.xci",false));
    assert(!iz_archive_set_updates_enabled("games/bundled.nup",false));
    unsigned char check[IZ_IMPORT_ID_SIZE];identity(source,check);assert(!memcmp(check,base,sizeof check));
    identity(update,check);assert(!memcmp(check,patch,sizeof check));
    puts("Adjacent updates: default-on, real cache selection between preserved base/update imports, split names, sync/publish faults, interrupted preference recovery, corruption and unchanged source files passed.");
}
