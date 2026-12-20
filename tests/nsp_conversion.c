#include <assert.h>
#include "checked_file_io.h"
#include "switch_archive_internal.h"
#include "switch1/archive_preview.h"
#include "nsp_convert.h"
#include "nsp_progress.h"

typedef Digest FastSha256;
static void fsha256_init(Digest *h) {assert(digest_begin(h));}
static void fsha256_update(Digest *h,const void *p,size_t n) {assert(digest_add(h,p,n));}
static void fsha256_final(Digest *h,unsigned char out[32]) {assert(digest_end(h,out));}
static void fsha256(const void *p,size_t n,unsigned char out[32]) {
    Digest d={0}; fsha256_init(&d);fsha256_update(&d,p,n);fsha256_final(&d,out);
}
typedef struct { IzSwitchArchivePreview *preview; char error[256]; } IzNszImport;
typedef struct { uint64_t other_id,title_id; uint32_t version; } PkgMeta;
typedef struct { char name[64]; bool ncz; uint64_t offset,size; } PkgEntry;
typedef struct { int count; PkgEntry entries[2]; } Pkg;
typedef struct { uint64_t size; } Nca;
enum { META_PATCH, META_APPLICATION, PKG_MAX_ENTRIES=2 };
static PkgMeta meta={UINT64_C(0x0100000000010000),UINT64_C(0x0100000000010000),0};
static uint32_t revision=0;
static const PkgMeta *pkg_meta(Pkg *p,int t,int i){
    (void)p; if (i) return NULL;
    meta.version=t==META_PATCH ? revision : 0;
    return &meta;
}
static bool error(IzNszImport *job,const char *s){strcpy(job->error,s);return false;}
static unsigned char payload[1024];
static bool bad_hash, cancel, damage;
static size_t amount=sizeof payload;
static bool nca_open(Pkg *p,int i,Nca *n,char *e,size_t size){
    (void)p;(void)i;(void)e;(void)size;n->size=amount;return true;
}
static void nca_close(Nca *n){(void)n;}
static bool nca_read_raw(Nca *n,uint64_t pos,void *buf,size_t len) {
    assert(pos+len<=n->size); memcpy(buf,payload+pos,len);return true;
}
#include "switch1/nsp_package.inc"
bool iz_switch1_nsp_stream(const char *source,const char *keys,BrNspRequest *r,char err[256]) {
    (void)keys;
    IzSwitchArchivePreview view={.conversion=r};
    IzNszImport job={.preview=&view};
    IzSwitchArchive *a=iz_archive_create(source);
    Pkg pkg={.count=2,.entries={{.ncz=true},{"extra.xml",false,0,6}}};
    unsigned char hash[32];
    fsha256(payload,amount,hash);
    if (bad_hash) hash[0]^=1;
    for (int i=0;i<16;++i) sprintf(pkg.entries[0].name+2*i,"%02x",hash[i]);
    strcat(pkg.entries[0].name,".ncz");
    bool ok=br_nsp_package(&job,&pkg,a);
    strcpy(err,job.error);
    iz_archive_destroy(a);
    return ok;
}
static uint64_t available=4096;
bool iz_layered_free_space(uint64_t *n){*n=available;return true;}
static void put(const char *path,const char *text){
    FILE *f=fopen(path,"wb"); assert(f && fputs(text,f)>=0 && !fclose(f));
}
static bool progress(void *context,const char *name,uint64_t pos,uint64_t size){
    (void)context; assert(pos<=size);
    if(damage && !strcmp(name,"Writing game") && pos==size)
        put("sdmc:/game.nsp.brerun-pending/game.nsp.001","bad");
    return !cancel;
}
static void test_progress(void) {
    const uint64_t mib=1048576, sec=1000000000;
    BrNspClock c={0};
    BrNspSample r;
    assert(br_nsp_sample(&c,&r,100*mib,true,"Writing update",0,10*mib,0));
    assert(!br_nsp_sample(&c,&r,100*mib,true,"Writing update",mib,10*mib,sec/10));
    assert(br_nsp_sample(&c,&r,100*mib,true,"Writing update",10*mib,10*mib,sec));
    assert(r.percent==5 && r.step==1 && r.steps==4 && r.mib_s==10 && r.eta==19);
    assert(br_nsp_sample(&c,&r,100*mib,true,"Checking update",0,10*mib,sec));
    assert(r.percent==5 && r.step==2);
    assert(br_nsp_sample(&c,&r,100*mib,true,"Checking update",10*mib,10*mib,sec+sec/2));
    assert(r.mib_s==20 && r.eta==14 && r.percent==10);
    assert(br_nsp_sample(&c,&r,100*mib,true,"Finishing NSP",10*mib,10*mib,2*sec) && r.percent==10);
    assert(br_nsp_sample(&c,&r,100*mib,true,"Writing game",0,90*mib,2*sec) && r.step==3);
    assert(br_nsp_sample(&c,&r,100*mib,true,"Writing game",90*mib,90*mib,11*sec));
    assert(r.percent==55 && r.eta==5);
    assert(br_nsp_sample(&c,&r,100*mib,true,"Checking game",0,90*mib,11*sec) && r.percent==55);
    assert(br_nsp_sample(&c,&r,100*mib,true,"Checking game",90*mib,90*mib,16*sec));
    assert(r.percent==99 && r.step==4 && !r.eta);
    c=(BrNspClock){0};
    assert(br_nsp_sample(&c,&r,10*mib,false,"Writing game",0,10*mib,0) && r.steps==2);
    assert(br_nsp_sample(&c,&r,10*mib,false,"Writing game",10*mib,10*mib,sec) && r.percent==50);
    assert(br_nsp_sample(&c,&r,10*mib,false,"Checking game",0,10*mib,sec) && r.percent==50);
    char time[24]; br_nsp_time(time,3723); assert(!strcmp(time,"01:02:03"));
}
int main(void){
    test_progress();
    assert(!mkdir("sdmc:",0700));
    const char *path="sdmc:/game.nsz", *target="sdmc:/game.nsp", *upd="sdmc:/game.nsz.update.nsz";
    put(path,"sample");
    BrNspPlan p;
    assert(!br_nsp_plan(&p,path,"",1,""));
    assert(br_nsp_plan(&p,path,"",0,"") && p.game.split && p.required>sizeof payload);
    assert(!br_nsp_remove_source(&p));
    available=10;
    assert(!br_nsp_write(&p,"",progress,NULL) && !present(target));
    available=4096;
    for (int k=0;k<3;++k) {
        bad_hash=k==0; cancel=k==1; damage=k==2;
        assert(br_nsp_plan(&p,path,"",0,""));
        assert(!br_nsp_write(&p,"",progress,NULL) && !br_nsp_remove_source(&p));
        assert(!present("sdmc:/game.nsp.brerun-pending") && !present(target) && present(path));
    }
    damage=false;
    put(target,"existing"); assert(!br_nsp_plan(&p,path,"",0,"")); assert(!unlink(target));
    put(upd,"sample");
    assert(!br_nsp_plan(&p,path,upd,0,"")); // Equal revisions are not a valid update.
    revision=393216;
    assert(br_nsp_plan(&p,path,upd,0,""));
    assert(p.required==2*p.game.package.bytes && br_nsp_write(&p,"",progress,NULL));
    char found[512];
    assert(iz_archive_find(target,found)==1 && !strcmp(found,p.game.first));
    IzSwitchArchive *a=iz_archive_create(found);
    char data[1024];
    assert(a && iz_archive_read(a,p.game.package.header_size,data,amount) && !memcmp(data,payload,amount));
    assert(iz_archive_read(a,p.game.package.bytes-6,data,6) && !memcmp(data,"sample",6));
    assert(iz_archive_read(a,64,data,37) && !strcmp(data+32,".nca"));
    iz_archive_destroy(a);
    assert(iz_archive_find_update(p.game.first,found)==1 && !strcmp(found,p.update.first));
    BrNspPlan second;
    assert(br_nsp_plan(&second,path,upd,0,"") && !second.required);
    assert(br_nsp_write(&second,"",progress,NULL) && !br_nsp_remove_source(&second));
    assert(br_nsp_original(&p.game) && br_nsp_original(&p.update));
    put(path,"alter!");
    assert(!br_nsp_remove_source(&p) && present(path) && present(upd));
    put(path,"sample");
    IzSwitchArchive *restored=iz_archive_create(path);
    assert(restored);p.game.stamp=restored->stamp;iz_archive_destroy(restored);
    put(upd,"alter!");
    assert(!br_nsp_remove_source(&p) && present(path) && present(upd));
    put(upd,"sample");
    restored=iz_archive_create(upd);
    assert(restored);p.update.stamp=restored->stamp;iz_archive_destroy(restored);
    assert(br_nsp_remove_source(&p) && !present(path) && !present(upd));
    assert(!br_nsp_remove_source(&p) && present(p.game.first) && present(p.update.first));
    assert(iz_archive_find_update(p.game.first,found)==1 && !strcmp(found,p.update.first));
    amount=32;
    path="sdmc:/smaller.nsz";
    put(path,"sample");
    assert(iz_archive_set_updates_enabled(path,false));
    assert(br_nsp_plan(&p,path,"",0,"") && !p.game.split && br_nsp_write(&p,"",progress,NULL));
    bool enabled;
    assert(iz_archive_updates_enabled(p.game.first,&enabled) && !enabled);
    put(p.game.first,"changed"); assert(!br_nsp_remove_source(&p) && present(path));
    path="sdmc:/Mario [0100000000010000][v0].nsz";
    upd="sdmc:/.packages/Mario [0100000000010800][v393216].nsz";
    assert(!mkdir("sdmc:/.packages",0700));
    put(path,"sample");put(upd,"sample");
    put("sdmc:/Mario [0100000000010000][v0].nsp.brerun-pending","stale");
    assert(iz_archive_find_update(path,found)==1 && !strcmp(found,upd));
    assert(br_nsp_plan(&p,path,upd,0,"") && br_nsp_write(&p,"",progress,NULL));
    assert(iz_archive_find_update(p.game.first,found)==1 && !strcmp(found,p.update.first));
    IzUpdateList list;
    assert(iz_archive_updates(p.game.first,&list) && list.active==1 && list.count==2);
    assert(!list.rows[1].enabled && iz_archive_toggle_update(p.game.first,&list,0,false));
    assert(iz_archive_find_update(p.game.first,found)==0 && present(upd));
    assert(present("sdmc:/Mario [0100000000010000][v0].nsp.brerun-pending"));
    assert(iz_archive_updates(p.game.first,&list) && !list.active);
    assert(iz_archive_toggle_update(p.game.first,&list,0,true));
    const char *older="sdmc:/.packages/Mario [0100000000010800][v65536].nsz";
    const char *dlc="sdmc:/.packages/Mario [0100000000011001][v0].nsz";
    put(older,"sample");put(dlc,"sample");
    assert(br_nsp_remove_source(&p) && !present(path) && !present(upd));
    assert(present(older) && present(dlc));
    assert(iz_archive_find_update(p.game.first,found)==1 && !strcmp(found,p.update.first));
    assert(iz_archive_updates(p.game.first,&list) && list.count==2);
    // Only the update needed conversion. The compressed input has mixed-width parts.
    path="sdmc:/Plain.nsp"; upd="sdmc:/Plain.nsp.update.nsz.00";
    const char *tail="sdmc:/Plain.nsp.update.nsz.001";
    put(path,"sample");put(upd,"sam");put(tail,"ple");
    assert(br_nsp_plan(&p,path,upd,meta.title_id,"") && br_nsp_write(&p,"",progress,NULL));
    assert(!br_nsp_original(&p.game) && br_nsp_original(&p.update));
    assert(iz_archive_find_update(path,found)==1 && !strcmp(found,p.update.first));
    assert(br_nsp_remove_source(&p) && present(path) && present(p.update.first));
    assert(!present(upd) && !present(tail));
    assert(iz_archive_find_update(path,found)==1 && !strcmp(found,p.update.first));
    // A browser-split update must not leave an empty, unreadable NSZ.
    path="sdmc:/Wrapped.nsp"; upd="sdmc:/Wrapped.nsp.update.nsz/Wrapped.nsp.update.nsz.001";
    assert(!mkdir("sdmc:/Wrapped.nsp.update.nsz",0700));
    put(path,"sample");put(upd,"sample");
    assert(br_nsp_plan(&p,path,upd,meta.title_id,"") && br_nsp_write(&p,"",progress,NULL));
    assert(br_nsp_remove_source(&p) && !present("sdmc:/Wrapped.nsp.update.nsz"));
    assert(iz_archive_updates(path,&list) && list.count==1 && list.active==1);
    // A named NSP is copied to follow its new base. It isn't an NSZ.
    path="sdmc:/Another.nsz"; upd="sdmc:/Another.nsz.update.nsp";
    put(path,"sample");put(upd,"sample");
    assert(br_nsp_plan(&p,path,upd,0,"") && br_nsp_write(&p,"",progress,NULL));
    assert(br_nsp_original(&p.game) && !br_nsp_original(&p.update));
    assert(br_nsp_remove_source(&p) && !present(path) && present(upd));
    assert(present(p.game.first) && present(p.update.first));
    // Even same-size changes to a verified update must stop the whole removal.
    path="sdmc:/Modified.nsz"; upd="sdmc:/Modified.nsz.update.nsz";
    put(path,"sample");put(upd,"sample");
    assert(br_nsp_plan(&p,path,upd,0,"") && br_nsp_write(&p,"",progress,NULL));
    FILE *f=fopen(p.update.first,"rb+");
    assert(f && !fseek(f,-1,SEEK_END) && fputc('!',f)!=EOF && !fclose(f));
    restored=iz_archive_create(p.update.first);
    assert(restored);p.update.result_stamp=restored->stamp;iz_archive_destroy(restored);
    assert(!br_nsp_remove_source(&p) && present(path) && present(upd));
    // An NSP reused on a later conversion doesn't grant deletion of its NSZ.
    path="sdmc:/Reuse.nsz"; upd="sdmc:/Reuse.nsz.update.nsz";
    put(path,"sample");put(upd,"sample");
    assert(br_nsp_plan(&p,path,upd,0,"") && br_nsp_write(&p,"",progress,NULL));
    assert(!unlink(p.game.first) && !unlink("sdmc:/Reuse.nsp.update.cfg"));
    assert(br_nsp_plan(&p,path,upd,0,"") && br_nsp_write(&p,"",progress,NULL));
    assert(br_nsp_original(&p.game) && p.update.existing && !br_nsp_original(&p.update));
    assert(br_nsp_remove_source(&p) && !present(path) && present(upd) && present(p.update.first));
    return 0;
}
