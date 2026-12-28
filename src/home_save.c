// SPDX-License-Identifier: GPL-2.0-only
// Import is separate from donor recovery. The only console save handle used
// here is read-only. All writes are confined to a fresh SD staging directory.
#include "home_save.h"
#include "settings.h"
#include "layered/upstream/lfs_run.h"
#include <switch.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

enum { MAX_SOURCES=9, MAX_ENTRIES=16384, MAX_NESTING=32, CHUNK=65536 };
typedef struct {
    uint64_t bytes, blocks;
    unsigned files, entries;
} Totals;
typedef struct {
    BrHomeSave *job;
    const char *self;
    IzSaveHistoryGame game;
    FsSaveDataInfo roster[MAX_SOURCES];
    char root[IZ_HISTORY_PATH];
    unsigned count, slot;
    bool direct,download_only;
    uint64_t block;
    Totals expected, current;
    BrHomePhase phase;
    unsigned char src[CHUNK], dst[CHUNK];
} Copy;

static bool failed(Copy *c,const char *reason) {
    if (!c->job->error) c->job->error=reason;
    return false;
}
static bool proceed(Copy *c) {
    return !atomic_load(&c->job->stop) || failed(c,"Canceled. No slot was created.");
}
static bool safe_session(Copy *c) {
    return proceed(c) && ((!lfs_in_place() && !lfs_language_pending()) ||
        failed(c,"Finish donor recovery in the original launcher first."));
}

static bool account(const FsSaveDataInfo *s) {
    return s->save_data_type==FsSaveDataType_Account;
}
static bool same_owner(const FsSaveDataInfo *a,const FsSaveDataInfo *b) {
    return a->save_data_type==b->save_data_type && a->uid.uid[0]==b->uid.uid[0] && a->uid.uid[1]==b->uid.uid[1];
}

// Require the same application, users and allocations even if the order changes.
// A second index or secondary save cannot share the same directory.
static bool roster(Copy *c,bool initial) {
    FsSaveDataInfoReader reader;
    if (R_FAILED(fsOpenSaveDataInfoReader(&reader,FsSaveDataSpaceId_User)))
        return failed(c,"Could not read the console save list.");
    bool ok=true;
    unsigned found=0,seen=0;
    for (unsigned page=0;ok;page++) {
        FsSaveDataInfo batch[8];
        s64 n=0;
        if (page>=8192 || !proceed(c) || R_FAILED(fsSaveDataInfoReaderRead(&reader,batch,8,&n)) || n<0 || n>8) {
            ok=failed(c,"Could not finish reading the console save list.");
            break;
        }
        if (!n) break;
        for (s64 i=0;i<n && ok;i++) {
            const FsSaveDataInfo *s=&batch[i];
            if (s->application_id!=c->game.title || (!account(s) && s->save_data_type!=FsSaveDataType_Device)) continue;
            if (!account(s) && (c->game.title>>56)!=4) continue;
            bool user=s->uid.uid[0] || s->uid.uid[1];
            if (s->save_data_space_id!=FsSaveDataSpaceId_User || s->system_save_data_id ||
                s->save_data_rank!=FsSaveDataRank_Primary || !s->save_data_id ||
                s->save_data_index || account(s)!=user || found==MAX_SOURCES) {
                ok=failed(c,"This save layout cannot be copied to one slot.");
                break;
            }
            unsigned k=0;
            while (k<c->count && !same_owner(s,c->roster+k) &&
                   (!initial || s->save_data_id!=c->roster[k].save_data_id)) k++;
            if (initial) {
                if (k!=c->count) { ok=failed(c,"Duplicate HOME save profile. No files copied."); break; }
                c->roster[c->count++]=*s;
            } else if (k==c->count || (seen&(1u<<k)) || c->roster[k].save_data_id!=s->save_data_id) {
                ok=failed(c,"The console save list changed. Try again.");
                break;
            }
            seen|=1u<<k;
            found++;
        }
    }
    fsSaveDataInfoReaderClose(&reader);
    return ok && (found==c->count || failed(c,"The console save list changed. Try again."));
}

static bool destination(Copy *c) {
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
    size_t count=0;
    unsigned available=0,reserved=0;
    if (!safe_session(c) ||
        !iz_save_history_roots(c->self,c->game.title,c->game.switch1,roots,&count) || !count ||
        !iz_save_free_slots(roots,count,&available) ||
        !iz_switch1_reserved_slots(c->self,c->game.title,&reserved))
        return failed(c,"Could not check the saved data folders.");
    unsigned lfs=iz_save_history_active_slot(c->self,roots[0],c->game);
    unsigned direct=iz_game_direct_slot(c->self,c->game.title);
    if (!lfs || lfs>9 || !direct || direct>9) return failed(c,"Could not check the selected slots.");
    if (c->direct) {
        char direct_root[IZ_HISTORY_PATH];
        if (!iz_game_data_path(c->self,c->game.title,direct_root,sizeof direct_root) ||
            !iz_direct_slots_ready(direct_root))
            return failed(c,"Could not check Direct slots.");
        strcpy(roots[0],direct_root);
    }
    available &= ~(reserved | (1u<<lfs) | (1u<<direct));
    if (c->slot) return (!strcmp(roots[0],c->root) && (available&(1u<<c->slot))) ||
        failed(c,"The destination changed. No existing slot was replaced.");
    for (unsigned n=1;n<=9;n++) if (available&(1u<<n)) {
        strcpy(c->root,roots[0]);
        c->slot=n;
        return true;
    }
    if (c->download_only) { strcpy(c->root,roots[0]); return true; }
    return failed(c,"No unused slot. Existing slots and backups were kept.");
}

static bool charge(Copy *c,uint64_t size) {
    uint64_t blocks=size/c->block+(size%c->block!=0);
    if (c->current.entries>=MAX_ENTRIES || size>UINT64_MAX-c->current.bytes ||
        blocks>UINT64_MAX-c->current.blocks) return failed(c,"Save exceeds the copy limits.");
    c->current.entries++;
    c->current.bytes+=size;
    c->current.blocks+=blocks;
    return true;
}

static bool file_pass(Copy *c,FsFileSystem *fs,const char *from,const char *to,s64 size) {
    if (size<0 || !charge(c,(uint64_t)size)) return false;
    c->current.files++;
    if (c->phase==BR_HOME_LOOKUP) return true;
    FsFile file;
    if (R_FAILED(fsFsOpenFile(fs,from,FsOpenMode_Read,&file))) return failed(c,"Could not open a HOME save file.");
    s64 actual=-1;
    const bool copy=c->phase==BR_HOME_COPY;
    bool ok=R_SUCCEEDED(fsFileGetSize(&file,&actual)) && size==actual;
    struct stat st;
    if (!copy) ok=ok && !lstat(to,&st) && S_ISREG(st.st_mode) && st.st_size==size;
    int fd=ok ? open(to,copy ? O_WRONLY|O_CREAT|O_EXCL : O_RDONLY,0600) : -1;
    ok=ok && fd>=0;
    for (s64 at=0;ok && at<size;) {
        const size_t n=size-at>CHUNK ? CHUNK : (size_t)(size-at);
        u64 got=0;
        if (!proceed(c) || R_FAILED(fsFileRead(&file,at,c->src,n,FsReadOption_None,&got)) || got!=n) {
            ok=failed(c,"Incomplete HOME save read. No slot created.");
            break;
        }
        ok=copy ? write(fd,c->src,n)==(ssize_t)n :
            read(fd,c->dst,n)==(ssize_t)n && !memcmp(c->src,c->dst,n);
        if (ok) atomic_fetch_add(&c->job->done,n);
        at+=(s64)n;
    }
    if (ok && copy) ok=!fsync(fd);
    if (ok && !copy) ok=read(fd,c->dst,1)==0;
    if (fd>=0 && close(fd)) ok=false;
    ok=ok && R_SUCCEEDED(fsFileGetSize(&file,&actual)) && size==actual;
    fsFileClose(&file);
    return ok || failed(c,copy ? "Save changed or SD write failed." : "Save comparison failed. No slot created.");
}

static bool check_dir(Copy *c,const char *path,uint64_t count) {
    struct stat st;
    if (c->phase==BR_HOME_LOOKUP) return true;
    if (c->phase==BR_HOME_COPY) return !mkdir(path,0700);
    if (lstat(path,&st) || !S_ISDIR(st.st_mode)) return false;
    uint64_t remaining=0;
    DIR *d=iz_open_save_directory(path,&remaining);
    if (!d) return false;
    bool ok=remaining==count;
    return !closedir(d) && ok;
}

static bool safe_leaf(const char *s,size_t cap) {
    if (!memchr(s,0,cap) || !*s || strpbrk(s,"/\\:*?\"<>|")) return false;
    for (size_t i=0;s[i];i++) if ((unsigned char)s[i]<32) return false;
    char last=s[strlen(s)-1];
    return last!='.' && last!=' ';
}

static bool walk(Copy *c,FsFileSystem *fs,const char *source,const char *target,unsigned depth) {
    if (depth>MAX_NESTING || !proceed(c)) return false;
    FsDir dir;
    if (R_FAILED(fsFsOpenDirectory(fs,source,FsDirOpenMode_ReadDirs|FsDirOpenMode_ReadFiles,&dir))) return false;
    s64 left=-1;
    bool ok=R_SUCCEEDED(fsDirGetEntryCount(&dir,&left)) && left>=0 && left<=MAX_ENTRIES &&
        check_dir(c,target,(uint64_t)left) && charge(c,0);
    while (ok) {
        FsDirectoryEntry item;
        s64 n=0;
        if (!proceed(c) || R_FAILED(fsDirRead(&dir,&n,1,&item)) || n<0 || n>1 || n>left) { ok=false; break; }
        if (!n) { ok=left==0; break; }
        --left;
        if (!safe_leaf(item.name,sizeof item.name)) { ok=false; break; }
        char from[IZ_HISTORY_PATH],to[IZ_HISTORY_PATH];
        int a=snprintf(from,sizeof from,"%s%s%s",source,depth ? "/" : "",item.name);
        int b=snprintf(to,sizeof to,"%s/%s",target,item.name);
        if (a<=0 || (size_t)a>=sizeof from || b<=0 || (size_t)b>=sizeof to) { ok=false; break; }
        ok=item.type==FsDirEntryType_Dir ? walk(c,fs,from,to,depth+1) :
            item.type==FsDirEntryType_File && file_pass(c,fs,from,to,item.file_size);
    }
    fsDirClose(&dir);
    return ok;
}

static bool read_sources(Copy *c,const char *stage,BrHomePhase phase) {
    c->current=(Totals){0};
    c->phase=phase;
    atomic_store(&c->job->done,0);
    atomic_store(&c->job->phase,phase);
    if (phase==BR_HOME_VERIFY && !check_dir(c,stage,c->count))
        return failed(c,"The staged profiles changed. No slot created.");
    for (unsigned i=0;i<c->count;i++) {
        const FsSaveDataInfo *s=&c->roster[i];
        char path[IZ_HISTORY_PATH];
        int n=account(s) ? snprintf(path,sizeof path,"%s/%016llx%016llx",stage,
            (unsigned long long)s->uid.uid[1],(unsigned long long)s->uid.uid[0]) :
            snprintf(path,sizeof path,"%s/device",stage);
        if (!proceed(c) || n<=0 || (size_t)n>=sizeof path) return false;
        FsSaveDataAttribute attr={.application_id=s->application_id,.uid=s->uid,.save_data_type=s->save_data_type,
            .save_data_rank=s->save_data_rank,.save_data_index=s->save_data_index};
        FsFileSystem fs;
        if (R_FAILED(fsOpenReadOnlySaveDataFileSystem(&fs,FsSaveDataSpaceId_User,&attr)))
            return failed(c,"Cannot read this HOME save. Close the game and retry.");
        bool ok=walk(c,&fs,"/",path,0);
        fsFsClose(&fs);
        if (!ok) return failed(c,"Could not copy the full save tree. Check paths and SD space.");
    }
    if (phase==BR_HOME_LOOKUP) return true;
    return (c->expected.files==c->current.files && c->expected.bytes==c->current.bytes &&
            c->expected.entries==c->current.entries) || failed(c,"HOME data changed. Retry with the game closed.");
}

static bool stage_pass(void *context,const char *stage,bool verify) {
    Copy *c=context;
    if (!destination(c) || !roster(c,false)) return false;
    if (!read_sources(c,stage,verify ? BR_HOME_VERIFY : BR_HOME_COPY) || !proceed(c)) return false;
    if (verify) {
        atomic_store(&c->job->phase,BR_HOME_COMMIT);
        if (!roster(c,false) || !destination(c)) return false;
    }
    return true;
}

static IzSaveBackupResult import_locked(Copy *c) {
    BrHomeSave *job=c->job;
    if (!safe_session(c) || !roster(c,true)) return IZ_SAVE_BACKUP_ERROR;
    if (!c->count) return IZ_SAVE_BACKUP_EMPTY;
    if (!destination(c) || !iz_app_data_prepare(c->self) || !iz_game_layout_prepare(c->root))
        return IZ_SAVE_BACKUP_ERROR;
    struct statvfs space;
    if (statvfs(c->root,&space) || !(c->block=space.f_frsize ? space.f_frsize : space.f_bsize)) {
        failed(c,"Could not check the free space on the SD card.");
        return IZ_SAVE_BACKUP_ERROR;
    }
    if (!read_sources(c,c->root,BR_HOME_LOOKUP)) return IZ_SAVE_BACKUP_ERROR;
    c->expected=c->current;
    if (!c->expected.files) return IZ_SAVE_BACKUP_EMPTY;
    uint64_t overhead=(uint64_t)c->expected.entries-c->expected.files+2;
    if (space.f_bavail<overhead || space.f_bavail-overhead<c->expected.blocks) {
        failed(c,"Not enough space on the SD card.");
        return IZ_SAVE_BACKUP_ERROR;
    }
    atomic_store(&job->total,c->expected.bytes);
    IzSaveBackupResult result=iz_save_stage_home(c->root,c->slot,false,stage_pass,c);
    if (result==IZ_SAVE_BACKUP_DONE || result==IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED) {
        job->slot=c->slot;
        for (unsigned i=0;i<c->count;i++) {
            if (account(c->roster+i)) ++job->accounts;
            else job->device=true;
        }
    }
    return result;
}

IzSaveBackupResult br_home_import(const char *self,IzSaveHistoryGame game,BrHomeSave *job) {
    if (!job) return IZ_SAVE_BACKUP_ERROR;
    job->slot=job->accounts=0;
    job->device=false;
    job->error=NULL;
    atomic_store(&job->total,0);
    atomic_store(&job->done,0);
    atomic_store(&job->phase,BR_HOME_LOOKUP);
    if (((game.title>>56)!=1 && (game.title>>56)!=4) || (game.title&0xfff)) {
        job->error="Select a base game with a known title ID.";
        return IZ_SAVE_BACKUP_ERROR;
    }
    if (!iz_save_metadata_begin()) {
        job->error="Another save operation is in progress.";
        return IZ_SAVE_BACKUP_ERROR;
    }
    Copy *c=calloc(1,sizeof *c);
    IzSaveBackupResult result=IZ_SAVE_BACKUP_ERROR;
    if (c) {
        c->game=game;
        c->self=self;
        c->job=job;
        result=import_locked(c);
        free(c);
    } else job->error="Not enough memory to copy the save.";
    iz_save_metadata_end();
    if (result==IZ_SAVE_BACKUP_ERROR && !job->error)
        job->error="Could not finish the copy. Check the SD card.";
    return result;
}

typedef struct {
    Copy *copy;
    const IzSaveFolder *folder;
} FolderPass;

static bool folder_pass(void *context,const char *stage,bool verify) {
    FolderPass *pass=context;
    Copy *c=pass->copy;
    if (!destination(c)) return false;
    atomic_store(&c->job->phase,verify ? BR_HOME_VERIFY : BR_HOME_COPY);
    if (!iz_folder_copy(pass->folder,stage,verify) || !proceed(c)) return false;
    if (verify) {
        atomic_store(&c->job->phase,BR_HOME_COMMIT);
        if (!destination(c)) return false;
    }
    return true;
}

static IzSaveBackupResult folder_locked(Copy *c,IzSaveFolder *folder,unsigned index,bool review) {
    if (!safe_session(c)) return IZ_SAVE_BACKUP_ERROR;
    const bool named=review && index==BR_HOME_NAMED_EXPORT;
    if (named) {
        if (folder->title!=c->game.title || folder->external || !folder->digest[0])
            return IZ_SAVE_BACKUP_ERROR;
        folder->index=0;
        folder->count=1;
    } else if (review) {
        if (!iz_folder_select(folder,c->game.title,index)) {
            failed(c,"No save found. Use a BreRun export or place save/ or lfs-save/ inside SD:/BreRun/imports/<TitleID>/.");
            return IZ_SAVE_BACKUP_ERROR;
        }
    } else {
        if (!folder->slot || folder->slot>9 || folder->title!=c->game.title || !folder->digest[0])
            return IZ_SAVE_BACKUP_ERROR;
        strcpy(c->root,folder->root);
        c->slot=folder->slot;
    }
    c->direct=folder->direct;
    c->download_only=review && !folder->external;
    if (!destination(c)) return IZ_SAVE_BACKUP_ERROR;
    struct statvfs space;
    if (statvfs("sdmc:/",&space) || !(c->block=space.f_frsize ? space.f_frsize : space.f_bsize)) {
        failed(c,"Could not check the free space on the SD card.");
        return IZ_SAVE_BACKUP_ERROR;
    }
    IzSaveFolder checked=*folder;
    checked.slot=c->slot ? c->slot : 1;
    strcpy(checked.root,c->root);
    if (!iz_folder_inspect(&checked,c->block) || ((!review || named) && strcmp(checked.digest,folder->digest))) {
        failed(c,folder->external ? "The source changed or has an unsupported layout. Check the original save folder." :
                 "This export changed, is incomplete or belongs to a different game. Check the original files.");
        return IZ_SAVE_BACKUP_ERROR;
    }
    checked.slot=c->slot;
    if (c->download_only && space.f_bavail<checked.blocks) checked.slot=0;
    else if (space.f_bavail<checked.blocks) {
        failed(c,"Not enough space for this export on the SD card.");
        return IZ_SAVE_BACKUP_ERROR;
    }
    if (!proceed(c)) return IZ_SAVE_BACKUP_ERROR;
    *folder=checked;
    atomic_store(&c->job->total,folder->bytes);
    if (review) return IZ_SAVE_BACKUP_DONE;
    if (!iz_app_data_prepare(c->self) || !destination(c)) return IZ_SAVE_BACKUP_ERROR;
    FolderPass pass={c,folder};
    IzSaveBackupResult result=iz_save_stage_home(c->root,c->slot,folder->direct,folder_pass,&pass);
    if (result==IZ_SAVE_BACKUP_DONE || result==IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED) {
        c->job->slot=c->slot;
        c->job->accounts=folder->profiles;
        c->job->device=folder->device;
    }
    return result;
}

IzSaveBackupResult br_folder_import(const char *self,IzSaveHistoryGame game,BrHomeSave *job,
                                    IzSaveFolder *folder,unsigned index,bool review) {
    job->slot=job->accounts=0;
    job->device=false;
    job->error=NULL;
    if (!iz_save_metadata_begin()) {
        job->error="Another save operation is in progress.";
        return IZ_SAVE_BACKUP_ERROR;
    }
    Copy *c=calloc(1,sizeof *c);
    IzSaveBackupResult result=IZ_SAVE_BACKUP_ERROR;
    if (c) {
        c->self=self;
        c->game=game;
        c->job=job;
        result=folder_locked(c,folder,index,review);
        free(c);
    }
    iz_save_metadata_end();
    if (result==IZ_SAVE_BACKUP_ERROR && !job->error)
        job->error="Could not verify the copy. Check the SD card and try again.";
    return result;
}
#include "save_batch.inc"
