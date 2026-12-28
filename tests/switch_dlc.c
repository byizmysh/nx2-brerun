#include "layered/switch_dlc.h"
#include "nsz_import.h"
#include "dump_sections.h"
#include <assert.h>
#include <unistd.h>
#include <stdatomic.h>

#define GAME UINT64_C(0x0100698009c6e000)
#define ID (GAME+0x1001)
#define ROOT "sdmc:/Games/Switch1/"
#define SOURCE ROOT "Blasphemous [0100698009C6E000][v0] (3.56 GB).nsz"
#define PACK ROOT ".packages/Blasphemous [DLC The Golden Burden] [0100698009C6F001][v0].nsp"
#define DATA "sdmc:/data"
static int imports, previews;
static bool wrong_id, interrupt, bad_package;
static unsigned revision = 5;

static bool error(IzNszImport *job,const char *detail) {
    snprintf(job->error,sizeof job->error,"%s",detail);
    return false;
}
static bool close_synced(FILE *f) {
    bool ok=!fflush(f) && !fsync(fileno(f)); return !fclose(f) && ok;
}
bool iz_switch1_member_preview(const char *source,const char *reader,uint64_t member,bool cover,bool inspect,const char *patch,IzSwitchArchivePreview *info) {
    assert(!inspect && !patch && (!member || member==GAME));
    assert(!strcmp(source,SOURCE) && reader && !cover);
    ++previews;
    *info=(IzSwitchArchivePreview){.title=GAME,.update_version=revision};
    return true;
}
bool nca_open(Pkg *pkg,int index,Nca *n,char *err,size_t cap) {
    (void)n;(void)err;(void)cap;
    return index==0 && pkg->count==1;
}
void nca_close(Nca *n) {(void)n;}
bool stage_romfs(Nca *base,Nca *patch,const RomfsSink *sink,char *err,size_t cap) {
    (void)base; (void)err; (void)cap; assert(!patch);
    unsigned char rom[516]={0}, copy[516];
    uint64_t header[10]={80,512,1,513,1,514,1,515,1,512};
    memcpy(rom,header,sizeof header);
    void *p=sink->user;
    if (!sink->begin(p,sizeof rom) || !sink->write(p,0,rom,128) || interrupt) return false;
    return sink->write(p,128,rom+128,sizeof rom-128) && sink->progress(p,128,sizeof rom) &&
        sink->finish_writes(p) && sink->read(p,0,copy,sizeof copy) && !memcmp(copy,rom,sizeof rom);
}
#include "switch1/dlc_import.inc"

void r129_iz_nsz_import(void *arg) {
    ++imports;
    IzNszImport *job=arg;
    assert(!strcmp(job->source,PACK));
    static Pkg pkg;
    pkg=(Pkg){.count=1,.meta_count=1};
    pkg.metas[0]=(PkgMeta){.type=META_AOC,.title_id=ID,.other_id=wrong_id?GAME+1:GAME,.version=3,.required=4,.count=1};
    pkg.metas[0].contents[0].type=CONTENT_DATA;
    pkg.entries[0]=(PkgEntry){.content_type=NCA_DATA,.program_id=bad_package?ID+1:ID,.nca=true};
    strcpy(pkg.entries[0].name,"00000000000000000000000000000000.nca");
    job->succeeded=import_addon(job,&pkg);
}
static void put(const char *path) {
    FILE *f=fopen(path,"wb"); assert(f && fputs("fixture",f)>=0 && !fclose(f));
}
static IzDlcList list;
static IzAddonCatalog catalog;
static char message[640];
static bool load(void) {
    IzDlcRequest request={.reader_path="fixture"};
    return iz_dlc_for_launch(SOURCE,DATA,GAME,&request,&catalog,message,sizeof message);
}
static void scan(bool enabled, bool prepared) {
    list.game=GAME;
    assert(iz_dlc_scan(&list,SOURCE,DATA));
    assert(list.count==1 && list.rows[0].enabled==enabled && list.rows[0].prepared==prepared);
    assert(list.rows[0].id==ID && !strcmp(list.rows[0].name,"The Golden Burden"));
}
int main(void) {
    assert(!mkdir("sdmc:",0700) && !mkdir("sdmc:/Games",0700) && !mkdir(ROOT,0700));
    assert(!mkdir(ROOT ".packages",0700) && !mkdir(DATA,0700));
    put(SOURCE);put(DATA "/save-sentinel");
    put(ROOT ".packages/Other [0100698009C70001].nsp");
    put(ROOT ".packages/Update [0100698009C6E800].nsz");
    assert(load() && !catalog.count && !imports && !previews);
    IzDlcIndex *idx=NULL;
    list.game=GAME;
    assert(iz_dlc_card_scan(&list,SOURCE,DATA,&idx) && idx && !list.count);
    put(PACK);
    // A live content operation always sees a new file, even during a card scan.
    assert(iz_dlc_scan(&list,SOURCE,DATA) && list.count==1);
    iz_dlc_index_drop(&idx);
    assert(iz_dlc_card_scan(&list,SOURCE,DATA,&idx) && list.count==1);
    assert(!list.rows[0].duplicate && list.rows[0].enabled);
    list.game=GAME+0x2000;
    assert(iz_dlc_card_scan(&list,SOURCE,DATA,&idx) && !list.count);
    list.game=GAME;
    assert(iz_dlc_card_scan(&list,SOURCE,DATA,&idx) && list.count==1);
    iz_dlc_index_drop(&idx);
    assert(!idx);
    scan(true,false);
    assert(iz_dlc_toggle(&list,0,DATA));
    assert(load() && !catalog.count && !imports);
    scan(false,true);
    assert(iz_dlc_toggle(&list,0,DATA));
    wrong_id=true; assert(!load() && !catalog.count); wrong_id=false;
    bad_package=true; assert(!load() && !catalog.count); bad_package=false;
    revision=0; assert(load() && !catalog.count); revision=5;
    interrupt=true; assert(!load() && !catalog.count); interrupt=false;
    scan(true,false);
    assert(load() && catalog.count==1 && catalog.ids[0]==1 && !strcmp(catalog.path,"/data/dlc/aoc"));
    const int done=imports;
    scan(true,true);
    assert(load() && catalog.count==1 && imports==done);
    assert(iz_archive_set_updates_enabled(SOURCE,false));
    assert(load() && !catalog.count && imports==done);
    scan(true,true);
    assert(iz_archive_set_updates_enabled(SOURCE,true));
    assert(load() && catalog.count==1 && imports==done);
    revision=1; assert(!load() && strstr(message,"newer"));revision=5;
    assert(iz_dlc_toggle(&list,0,DATA));
    assert(load() && catalog.count==0);
    scan(false,true);
    assert(iz_dlc_toggle(&list,0,DATA));
    assert(load() && catalog.count==1 && imports==done);
    scan(true,true);
    uint64_t stamp,bytes;
    assert(iz_dlc_review_prepared(DATA,GAME,&list.rows[0],&stamp,&bytes) && bytes);
    assert(!iz_dlc_remove_prepared(DATA,GAME,&list.rows[0],stamp+1));
    put(DATA "/dlc/aoc/0100698009c6f001/extra");
    assert(!iz_dlc_remove_prepared(DATA,GAME,&list.rows[0],stamp));
    assert(!unlink(DATA "/dlc/aoc/0100698009c6f001/extra"));
    assert(iz_dlc_remove_prepared(DATA,GAME,&list.rows[0],stamp));
    assert(!access(PACK,F_OK) && !access(SOURCE,F_OK));
    scan(true,false);
    assert(load() && catalog.count==1);
    put(DATA "/dlc/aoc/0100698009c6f001/romfs.bin");
    assert(!iz_dlc_review_prepared(DATA,GAME,&list.rows[0],&stamp,&bytes));
    assert(!load() && strstr(message,"verify"));
    scan(true,true);
    assert(iz_dlc_toggle(&list,0,DATA) && load() && !catalog.count);
    assert(!access(DATA "/save-sentinel",F_OK) && !access(PACK,F_OK) && !access(SOURCE,F_OK));
    puts("Switch 1 DLC: default On, disable before import, owner and data checks, version, interruption, verified publication, reuse, corruption and disable passed.");
}
