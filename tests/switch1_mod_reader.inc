// Feed the real Switch 1 Direct mod adapter from a temporary, local SD tree.
// Only the libnx directory calls and the final RomFS table insertions are fakes.
#include "layered/modsets.h"
#include <dirent.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t s64;
typedef int FsFileSystem;
typedef struct { DIR *d; char path[768]; } FsDir;
typedef struct { char name[256]; int type; s64 file_size; } FsDirectoryEntry;
enum { FsDirOpenMode_ReadDirs=1, FsDirOpenMode_ReadFiles=2, FsDirEntryType_Dir=0, FsDirEntryType_File=1 };
#ifndef FS_MAX_PATH
#define FS_MAX_PATH 0x300
#endif
#define NONE UINT32_MAX
static int fail_read, opened;
static int fsFsOpenDirectory(FsFileSystem *sd, const char *path, unsigned mode, FsDir *dir) {
    assert(sd && mode==3 && *path=='/');
    assert(snprintf(dir->path,sizeof dir->path,"sdmc:%s",path)<(int)sizeof dir->path);
    dir->d=opendir(dir->path);
    if(dir->d) ++opened;
    return !dir->d;
}
static void fsDirClose(FsDir *dir) { assert(!closedir(dir->d)); --opened; }
static int fsDirRead(FsDir *dir,s64 *got,size_t count,FsDirectoryEntry *files) {
    *got=0;
    if(fail_read && opened>1) return -1;
    struct dirent *entry;
    while ((size_t)*got<count && (entry=readdir(dir->d))) {
        if(!strcmp(entry->d_name,".") || !strcmp(entry->d_name,"..")) continue;
        struct stat st;
        assert(!fstatat(dirfd(dir->d),entry->d_name,&st,0));
        FsDirectoryEntry *f=files+(*got)++;
        strcpy(f->name,entry->d_name);
        f->type=S_ISDIR(st.st_mode)?FsDirEntryType_Dir:FsDirEntryType_File;
        f->file_size=st.st_size;
    }
    return 0;
}
typedef struct { char loose[2048],winner[768]; unsigned used,added,replaced,nested; } Rom;
static u32 child_find(Rom *r,u32 p,const u8 *name,u32 n,int type,u32 *slot) {
    (void)r;(void)p;(void)name;(void)n;(void)type;(void)slot;return NONE;
}
static char *loose_add(Rom *r,const char *path,u64 n) {
    if(r->used+n+1>sizeof r->loose)return NULL;
    char *result=r->loose+r->used; r->used+=n+1;return strcpy(result,path);
}
static u32 dir_under(Rom *r,u32 p,const u8 *name,u32 n) {
    (void)r;assert(!p && n==3 && !memcmp(name,"sub",3));return 1;
}
static int file_put(Rom *r,u32 p,const u8 *name,u32 n,u8 kind,u64 size,u64 at,u64 at2) {
    assert(kind==2 && !at2 && size && n==strlen((const char *)name));
    if(p) { assert(!strcmp((const char *)name,"extra")); ++r->nested; }
    else { assert(!strcmp((const char *)name,"common")); strcpy(r->winner,r->loose+at); }
    ++r->added; return 0;
}
#define nx2_log(fmt,path,x,y) do {(void)(path);(void)(x);(void)(y);}while(0)
#include "switch1/direct_mods.inc"
#undef nx2_log
static int read_mods(Rom *r) {
    memset(r,0,sizeof *r);
    FsFileSystem sd=0;
    BrModTree tree={.rom=r,.sd=&sd};
    char error[256];
    int result=br_mods(br_lay_mod,&tree,error,sizeof error);
    assert(!opened);
    return result;
}

static void read_dlc_mods(void) {
    char data[704];
    assert(iz_game_data_path(br_menu,br_expected,data,sizeof data));
    FsFileSystem sd=0;
    Rom base={0},addon={0},other={0};
    BrAddonSources list={0};
    BrModTree tree={.rom=&base,.sd=&sd,.addons=&list};
    char error[256];
    assert(br_mods(br_lay_mod,&tree,error,sizeof error)==4 && base.added==5);
    assert(list.count==2 && br_apply_addons(&list,7,&addon,&sd));
    assert(addon.added==2 && strstr(addon.winner,"/Color 2/aoc/0007/common"));
    assert(br_apply_addons(&list,1,&other,&sd) && !other.added);
    // Report the real overlay counts, never the files already in an image.
    BrAddonRun run;
    BrAddonReport result;
    char msg[160];
    br_addon_begin(&run,br_expected+0x800,data+5);
    br_addon_built(&run,br_expected+0x1001,other.replaced,other.added);
    br_addon_built(&run,br_expected+0x1007,addon.replaced,addon.added);
    br_addon_built(&run,br_expected+0x100a,3,0);
    run.report.state=BR_ADDON_READY;
    br_addon_finish(&run);
    assert(br_addon_read(data,br_expected,&result) && result.count==3);
    br_addon_message(&result,br_expected,br_expected+0x1007,msg,sizeof msg);
    assert(strstr(msg,"aoc/0007") && strstr(msg,"0 replaced, 2 added"));
    br_addon_message(&result,br_expected,br_expected+0x100a,msg,sizeof msg);
    assert(strstr(msg,"aoc/0010") && strstr(msg,"3 replaced, 0 added"));
    br_addon_message(&result,br_expected,br_expected+0x1001,msg,sizeof msg);
    assert(strstr(msg,"No mod files applied"));
    br_addon_message(&result,br_expected,br_expected+0x1002,msg,sizeof msg);
    assert(strstr(msg,"not loaded"));
    br_addon_message(&result,br_expected,br_expected+0x2007,msg,sizeof msg);
    assert(strstr(msg,"No launch report"));
    assert(!br_addon_read(data,br_expected+0x1000,&result) && !result.count);

    // An early return, including a read error in a later pack, invalidates
    // the success snapshot and must not credit an earlier, unused image.
    br_addon_begin(&run,br_expected,data+5);
    assert(!br_addon_read(data,br_expected,&result));
    br_addon_built(&run,br_expected+0x1001,7,9);
    run.report.failed=br_expected+0x1007;
    run.report.state=BR_ADDON_MOD_ERROR;
    br_addon_finish(&run);
    assert(br_addon_read(data,br_expected,&result) && !result.count);
    br_addon_message(&result,br_expected,br_expected+0x1007,msg,sizeof msg);
    assert(strstr(msg,"Mod read failed"));
    br_addon_message(&result,br_expected,br_expected+0x1001,msg,sizeof msg);
    assert(strstr(msg,"preparation stopped"));

    br_addon_begin(&run,br_expected,data+5);
    run.report.state=BR_ADDON_OFF;
    br_addon_finish(&run);
    assert(br_addon_read(data,br_expected,&result));
    br_addon_message(&result,br_expected,br_expected+0x1007,msg,sizeof msg);
    assert(strstr(msg,"DLC was off"));
    FILE *damaged=fopen(run.path,"r+b");
    assert(damaged && fputc(1,damaged)!=EOF && !fclose(damaged));
    assert(!br_addon_read(data,br_expected,&result) && !result.count);
    assert(!truncate(run.path,17) && !br_addon_read(data,br_expected,&result));
    assert(!unlink(run.path));
    puts("PASS Direct DLC mod results, decimal folder indices, title isolation, aborted loads and damaged reports");
    br_drop_addons(&list);
    assert(!list.count && !list.head && !list.tail && !opened);
}
