// SPDX-License-Identifier: GPL-2.0-only
#include "switch_dlc.h"
#include "../archive_tag.h"
#include "../switch_archive.h"
#include <fcntl.h>
#include <inttypes.h>
#include <strings.h>
#include <unistd.h>

static bool belongs(uint64_t game, uint64_t id) {
    return (game >> 56) == 1 && !(game & 0xfff) && (id & 0xfff) &&
           (id & ~UINT64_C(0xfff)) == game + 0x1000;
}

static bool child(char out[512], const char *dir, const char *leaf) {
    int n = snprintf(out, 512, "%s/%s", dir, leaf);
    return n > 0 && n < 512;
}

static bool directory(const char *path, bool create) {
    struct stat st;
    if (create && mkdir(path, 0777) && errno != EEXIST) return false;
    if (lstat(path, &st)) return false;
    if (!S_ISDIR(st.st_mode)) { errno=ENOTDIR; return false; }
    return true;
}

static bool location(const char *data, char root[512], bool create) {
    char home[512];
    return data && !strncmp(data, "sdmc:/", 6) && child(home, data, "dlc") &&
        child(root, home, "aoc") && (!create || (directory(home, true) && directory(root, true)));
}

static IzDlcRow *row_for(IzDlcList *list, uint64_t id) {
    for (unsigned i=0; i<list->count; ++i)
        if (list->rows[i].id == id) return &list->rows[i];
    if (list->count == IZ_DLC_LIMIT) return NULL;
    IzDlcRow *row = &list->rows[list->count++];
    *row = (IzDlcRow){.id=id, .enabled=true};
    snprintf(row->name, sizeof row->name, "DLC %03" PRIX64, id & 0xfff);
    return row;
}

static void label(IzDlcRow *row, const char *name) {
    const char *p = name;
    while ((p=strchr(p, '['))) {
        ++p;
        if (strncasecmp(p,"DLC",3)) continue;
        p += 3;
        p += strspn(p, " :-");
        const char *end = strchr(p,']');
        if (end && end > p && (size_t)(end-p) < sizeof row->name) {
            snprintf(row->name, sizeof row->name, "%.*s", (int)(end-p), p);
            return;
        }
    }
}

static bool add_source(IzDlcList *list,IzDlcSources *copies,const char *dir,const char *name,uint64_t id) {
    char full[512];
    struct stat st;
    if (!child(full,dir,name) || lstat(full,&st)) return false;
    if (!S_ISREG(st.st_mode)) return true;
    IzDlcRow *row = row_for(list,id);
    if (!row) return false;
    if (copies && id==copies->id) {
        unsigned i=0;
        while (i<copies->count && strcasecmp(copies->files[i],full)) ++i;
        if (i==IZ_DLC_LIMIT) return false;
        if (i==copies->count) strcpy(copies->files[copies->count++],full);
    }
    if (row->source[0] && strcasecmp(row->source,full)) { row->duplicate=true; return true; }
    strcpy(row->source, full);
    label(row,name);
    return true;
}

// One directory at a time, never descend into arbitrary library subfolders.
static bool scan_dir(IzDlcList *list, const char *dir, bool prepared, IzDlcSources *copies) {
    if (!directory(dir,false)) return errno == ENOENT;
    DIR *d = opendir(dir);
    if (!d) return false;
    bool ok = true;
    while (ok) {
        errno = 0;
        struct dirent *entry = readdir(d);
        if (!entry) { ok = !errno; break; }
        const char *name = entry->d_name;
        if (name[0]=='.' || strpbrk(name,"/:\\")) continue;
        if (prepared) {
            if (strspn(name,"0123456789ABCDEFabcdef") != 16 ||
                (name[16] && strcmp(name+16,".off"))) continue;
            uint64_t id = strtoull(name,NULL,16);
            if (!belongs(list->game,id)) continue;
            IzDlcRow *row = row_for(list,id);
            if (!row || row->prepared) { ok=false; break; }
            row->prepared = true;
            row->enabled = name[16]==0;
        } else {
            const IzArchiveKind kind = iz_archive_kind(name,NULL);
            if ((kind!=IZ_ARCHIVE_NSP && kind!=IZ_ARCHIVE_NSZ) || !iz_archive_first(name)) continue;
            uint64_t id = iz_archive_title_tag(name);
            if (!belongs(list->game,id)) continue;
            ok=add_source(list,copies,dir,name,id);
        }
    }
    return !closedir(d) && ok;
}

// Keep only tagged candidates, not file contents. Bound heap use across
// all roots. Missing directories and incomplete scans are never memoized.
typedef struct { uint64_t id; char name[]; } DlcCandidate;
typedef struct { char dir[512]; unsigned count; DlcCandidate **items; } DlcFolder;
struct IzDlcIndex { DlcFolder folders[4]; unsigned next; };
static void drop_folder(DlcFolder *f) {
    for (unsigned i=0;i<f->count;i++) free(f->items[i]);
    free(f->items);
    *f=(DlcFolder){0};
}
void iz_dlc_index_drop(IzDlcIndex **index) {
    if (!index || !*index) return;
    for (unsigned i=0;i<4;i++) drop_folder(&(*index)->folders[i]);
    free(*index);
    *index=NULL;
}
static bool build_folder(DlcFolder *f,const char *dir) {
    DIR *d=opendir(dir);
    if (!d) return false;
    bool ok=false;
    for (;;) {
        errno=0;
        struct dirent *e=readdir(d);
        if (!e) { ok=!errno; break; }
        const char *name=e->d_name;
        if (*name=='.' || strpbrk(name,"/:\\")) continue;
        uint64_t id=iz_archive_title_tag(name);
        if ((id>>56)!=1 || !(id&0xfff)) continue;
        IzArchiveKind k=iz_archive_kind(name,NULL);
        if ((k!=IZ_ARCHIVE_NSP && k!=IZ_ARCHIVE_NSZ) || !iz_archive_first(name)) continue;
        size_t n=strlen(name)+1;
        if (n>512 || f->count>=1024) break;
        if (!(f->count%32)) {
            DlcCandidate **items=realloc(f->items,(f->count+32)*sizeof *items);
            if (!items) break;
            f->items=items;
        }
        DlcCandidate *item=malloc(sizeof *item+n);
        if (!item) break;
        item->id=id;
        memcpy(item->name,name,n);
        f->items[f->count++]=item;
    }
    if (closedir(d)) ok=false;
    if (ok) strcpy(f->dir,dir);
    else drop_folder(f);
    return ok;
}
static bool shared_scan(IzDlcList *list,const char *dir,IzDlcSources *copies,IzDlcIndex *index) {
    if (!index) return scan_dir(list,dir,false,copies);
    DlcFolder *f=NULL;
    for (unsigned i=0;i<4;i++)
        if (!strcmp(index->folders[i].dir,dir)) { f=&index->folders[i]; break; }
    if (!f) {
        if (!directory(dir,false)) return errno==ENOENT;
        f=&index->folders[index->next++%4];
        drop_folder(f);
        if (!build_folder(f,dir)) return scan_dir(list,dir,false,copies);
    }
    for (unsigned i=0;i<f->count;i++) {
        const DlcCandidate *item=f->items[i];
        if (belongs(list->game,item->id) && !add_source(list,copies,dir,item->name,item->id)) {
            drop_folder(f);
            return false;
        }
    }
    return true;
}

static bool packages(IzDlcList *list, const char *root, const char *leaf, IzDlcSources *copies, IzDlcIndex *index) {
    char dir[512], sub[512], title[256];
    if (!child(dir,root,".packages") || !shared_scan(list,dir,copies,index)) return false;
    size_t n = strcspn(leaf,"[");
    while (n && leaf[n-1]==' ') --n;
    if (!n || n>=sizeof title || *leaf=='.' || strpbrk(leaf,"/\\:")) return true;
    memcpy(title,leaf,n); title[n]=0;
    return child(sub,dir,title) && scan_dir(list,sub,false,copies);
}

static int order(const void *a, const void *b) {
    const IzDlcRow *x=a, *y=b;
    return (x->id > y->id) - (x->id < y->id);
}

bool iz_dlc_scan(IzDlcList *list, const char *source, const char *data) {
    return iz_dlc_sources(list,source,data,NULL);
}

static bool inventory(IzDlcList *list, const char *source, const char *data, IzDlcSources *copies, IzDlcIndex *index) {
    if (copies) copies->count=0;
    list->count = 0;
    char root[512], dir[512];
    const char *slash = strrchr(source,'/');
    if (!slash || strncmp(source,"sdmc:/",6) || (list->game>>56)!=1 ||
        (list->game & 0xfff) || !location(data,root,false)) return false;
    const char *leaf = slash+1;
    size_t base;
    if (iz_archive_kind(leaf,&base) && leaf[base]) {
        const char *parent=slash;
        while (parent>source && parent[-1]!='/') --parent;
        if (parent>source && (size_t)(slash-parent)==base && !strncasecmp(parent,leaf,base)) slash=parent-1;
    }
    const size_t n=(size_t)(slash-source);
    if (n<6 || n>=sizeof dir) return false;
    memcpy(dir, source, n); dir[n]=0;
    static const char shared[]="sdmc:/Games/Switch1";
    if (!scan_dir(list,root,true,NULL) || !shared_scan(list,dir,copies,index) || !packages(list,dir,leaf,copies,index) ||
        (strcasecmp(dir,shared) && !packages(list,shared,leaf,copies,index))) return false;
    qsort(list->rows,list->count,sizeof list->rows[0],order);
    return true;
}

bool iz_dlc_sources(IzDlcList *list,const char *source,const char *data,IzDlcSources *copies) {
    return inventory(list,source,data,copies,NULL);
}
bool iz_dlc_card_scan(IzDlcList *list,const char *source,const char *data,IzDlcIndex **index) {
    if (!*index) *index=calloc(1,sizeof **index);
    return inventory(list,source,data,NULL,*index);
}

typedef struct {
    uint64_t game, id, bytes;
    uint32_t revision, required;
} Receipt;

static bool verify(const char *dir, uint64_t game, uint64_t id, Receipt *meta) {
    char file[512];
    struct stat st;
    if (!directory(dir,false) || !child(file,dir,"content.bin") || lstat(file,&st) ||
        !S_ISREG(st.st_mode) || st.st_size!=sizeof *meta) return false;
    FILE *f=fopen(file,"rb");
    if (!f) return false;
    const bool read=fread(meta,1,sizeof *meta,f)==sizeof *meta && !ferror(f);
    return !fclose(f) && read && meta->game==game && meta->id==id &&
        child(file,dir,"romfs.bin") && !lstat(file,&st) && S_ISREG(st.st_mode) &&
        st.st_size>0 && (uint64_t)st.st_size==meta->bytes && iz_addon_image(file);
}

// Keep disabled copies outside the provider's 16-digit namespace. Only the
// last rename publishes a verified image. A retry can discard our temp files.
static bool discard_work(const char *dir) {
    if (!directory(dir,false)) return errno==ENOENT;
    const char *files[]={"romfs.bin","content.bin"};
    for (unsigned i=0; i<2; ++i) {
        char file[512]; struct stat st;
        if (!child(file,dir,files[i])) return false;
        if (lstat(file,&st)) { if (errno==ENOENT) continue; return false; }
        if (!S_ISREG(st.st_mode) || unlink(file)) return false;
    }
    return !rmdir(dir);
}

static bool receipt(const char *file, const Receipt *meta) {
    FILE *f=fopen(file,"wb");
    if (!f) return false;
    bool ok=fwrite(meta,1,sizeof *meta,f)==sizeof *meta && !fflush(f) && !fsync(fileno(f));
    return !fclose(f) && ok;
}

static bool absent(const char *path) {
    struct stat st;
    return lstat(path,&st) && errno==ENOENT;
}

static bool paths(const char *data, uint64_t id, char root[512], char on[512], char off[512]) {
    char leaf[32];
    snprintf(leaf,sizeof leaf,"%016" PRIx64,id);
    if (!location(data,root,true) || !child(on,root,leaf)) return false;
    strcat(leaf,".off");
    return child(off,root,leaf);
}

// A disabled add-on can be a verified pair or just an empty opt-out
// marker. Never recursively remove a title directory or an unknown file.
static bool review_prepared(const char *data,uint64_t game,const IzDlcRow *row,
                            uint64_t *stamp,uint64_t *bytes,char dir[512]) {
    char root[512],leaf[32],file[512];
    if (!row->prepared || !belongs(game,row->id) || !location(data,root,false) ||
        !directory(root,false)) return false;
    snprintf(leaf,sizeof leaf,"%016" PRIx64 "%s",row->id,row->enabled ? "" : ".off");
    if (!child(dir,root,leaf) || !directory(dir,false)) return false;
    DIR *d=opendir(dir);
    if (!d) return false;
    unsigned found=0;
    uint64_t hash=row->id;
    bool ok=true;
    for (;;) {
        errno=0;
        struct dirent *e=readdir(d);
        if (!e) { ok=!errno; break; }
        if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) continue;
        unsigned bit=!strcmp(e->d_name,"romfs.bin") ? 1 : !strcmp(e->d_name,"content.bin") ? 2 : 0;
        struct stat st;
        if (!bit || (found & bit) || !child(file,dir,e->d_name) || lstat(file,&st) ||
            !S_ISREG(st.st_mode)) { ok=false; break; }
        found|=bit;
        hash^=((uint64_t)st.st_size+((uint64_t)st.st_mtime<<16)+(uint64_t)st.st_ctime)*bit;
    }
    if (closedir(d) || !ok) return false;
    *bytes=0;
    if (!found && !row->enabled) { *stamp=hash; return true; }
    Receipt meta;
    if (found!=3 || !verify(dir,game,row->id,&meta)) return false;
    *stamp=hash^meta.revision^((uint64_t)meta.required<<32);
    *bytes=meta.bytes;
    return true;
}

bool iz_dlc_review_prepared(const char *data,uint64_t game,const IzDlcRow *row,uint64_t *stamp,uint64_t *bytes) {
    char dir[512];
    return review_prepared(data,game,row,stamp,bytes,dir);
}

bool iz_dlc_remove_prepared(const char *data,uint64_t game,const IzDlcRow *row,uint64_t stamp) {
    char dir[512],root[512],leaf[48],work[512];
    uint64_t current,bytes;
    if (!review_prepared(data,game,row,&current,&bytes,dir) || stamp!=current) return false;
    if (!bytes) return !rmdir(dir);
    // Retire into the normal staging area so interrupted cleanup never
    // publishes a half-removed add-on. Never clobber pending work.
    snprintf(leaf,sizeof leaf,".brerun-%016" PRIx64 ".tmp",row->id);
    return location(data,root,false) && child(work,root,leaf) && absent(work) &&
        !rename(dir,work) && discard_work(work);
}

bool iz_dlc_toggle(const IzDlcList *list, unsigned index, const char *data) {
    if (index>=list->count) return false;
    const IzDlcRow *row=list->rows+index;
    char root[512], on[512], off[512];
    if (!belongs(list->game,row->id) || !paths(data,row->id,root,on,off)) return false;
    if (row->enabled) {
        if (!absent(off)) return false;
        if (row->prepared) return directory(on,false) && !rename(on,off);
        // An empty .off directory records an opt-out before first launch.
        return absent(on) && !mkdir(off,0777);
    }
    if (!absent(on) || !directory(off,false)) return false;
    if (row->source[0] && !rmdir(off)) return true;
    Receipt meta;
    return verify(off,list->game,row->id,&meta) && !rename(off,on);
}

bool iz_dlc_prepare(const IzDlcList *list, const char *data, IzDlcExtract extract,
                    IzDlcRequest *job, char *error, size_t capacity) {
    for (unsigned i=0; i<list->count; ++i) {
        const IzDlcRow *row=list->rows+i;
        if (!row->enabled || row->prepared) continue;
        char root[512], on[512], off[512], work[512], file[512], leaf[40];
        snprintf(error,capacity,"Could not prepare DLC. Check the SD card or turn the add-on off.");
        if (!belongs(list->game,row->id) || !paths(data,row->id,root,on,off) ||
            !absent(on) || !absent(off) || !row->source[0] || !extract) return false;
        if (row->duplicate) {
            snprintf(error,capacity,"Multiple packages for %.90s. Keep one or turn this DLC off.",row->name);
            return false;
        }
        snprintf(leaf,sizeof leaf,".brerun-%016" PRIx64 ".tmp",row->id);
        if (!child(work,root,leaf) || !discard_work(work) || mkdir(work,0777)) return false;
        job->game=list->game; job->id=row->id; job->version=list->version;
        job->version_known=list->version_known;
        job->bytes=job->revision=job->required=0;
        error[0]=0;
        bool ok=child(job->file,work,"romfs.bin") && extract(row->source,job,error,capacity);
        if (ok) {
            Receipt meta={list->game,row->id,job->bytes,job->revision,job->required};
            ok=child(file,work,"content.bin") && receipt(file,&meta) &&
               verify(work,list->game,row->id,&meta) && absent(on) && !rename(work,on);
        }
        if (!ok) {
            discard_work(work);
            if (!*error) snprintf(error,capacity,"Could not store %.90s. Check free space or disable this DLC.",row->name);
            return false;
        }
    }
    error[0]=0;
    return true;
}

bool iz_dlc_catalog(const char *data, uint64_t game, IzAddonCatalog *out, uint32_t *required) {
    char root[512], leaf[24], dir[512];
    *required=0;
    if (!location(data,root,false)) return false;
    memset(out,0,sizeof *out);
    if (!directory(root,false)) return errno==ENOENT;
    if (strlen(root+5)>=sizeof out->path) return false;
    strcpy(out->path,root+5);
    DIR *d=opendir(root);
    if (!d) return false;
    bool ok=true;
    for (;;) {
        errno=0;
        struct dirent *e=readdir(d);
        if (!e) { ok=!errno; break; }
        if (strlen(e->d_name)!=16 || strspn(e->d_name,"0123456789abcdefABCDEF")!=16) continue;
        const uint64_t id=strtoull(e->d_name,NULL,16);
        if (!belongs(game,id)) continue;
        Receipt meta;
        snprintf(leaf,sizeof leaf,"%016" PRIx64,id);
        if (out->count>=128 || !child(dir,root,leaf) || !verify(dir,game,id,&meta)) { ok=false; break; }
        if (meta.required>*required) *required=meta.required;
        uint16_t index=id & 0xfff;
        unsigned i=out->count;
        while (i && out->ids[i-1]>index) { out->ids[i]=out->ids[i-1]; --i; }
        if (i && out->ids[i-1]==index) { ok=false; break; }
        out->ids[i]=index; ++out->count;
    }
    return !closedir(d) && ok;
}

#ifdef IZ_HAS_SWITCH1
#include "nsz_import.h"
extern void r129_iz_nsz_import(void *);

static bool extract_package(const char *source, IzDlcRequest *request, char *error, size_t capacity) {
    IzSwitchArchivePreview output={.dlc=request};
    IzNszImport job={.keys_path=request->reader_path, .preview=&output};
    if (strlen(source)>=sizeof job.source) return false;
    strcpy(job.source,source);
    atomic_init(&job.cancelled,false);
    atomic_init(&job.finished,false);
    atomic_init(&job.progress,0);
    r129_iz_nsz_import(&job);
    if (!job.succeeded)
        snprintf(error,capacity,"DLC %03" PRIx64 ": %.220s",request->id & 0xfff,
                 job.error[0] ? job.error : "Could not verify the package. Check free space and retry.");
    return job.succeeded;
}

bool iz_dlc_for_launch(const char *source, const char *data, uint64_t game, IzDlcRequest *request,
                       IzAddonCatalog *catalog, char *error, size_t capacity) {
    *catalog=(IzAddonCatalog){0};
    // Skip DLC completely on a base-only launch, even if its cache is damaged.
    char patch[IZ_ARCHIVE_PATH_CAP];
    bool updates_on;
    const int selected=iz_archive_resolve_for(source,request->member,patch,false,&updates_on);
    if (selected<0) {
        snprintf(error,capacity,"Could not verify the selected game update. Check Updates & DLC.");
        return false;
    }
    if (!selected) {
        if (iz_archive_kind(source,NULL)!=IZ_ARCHIVE_XCI || !updates_on) return true;
    }
    bool ok=false;
    IzDlcList *list=calloc(1,sizeof *list);
    if (!list) {
        snprintf(error,capacity,"Not enough memory to check DLC.");
        return false;
    }
    list->game=game;
    if (!iz_dlc_scan(list,source,data)) {
        snprintf(error,capacity,"Could not read the DLC list. Check the SD card and refresh.");
        goto done;
    }
    // A prepared image is still user data while updates are off. Do not mount,
    // verify, delete or rewrite it until the selected game has a patch again.
    bool prepare=false, enabled=false;
    for (unsigned i=0; i<list->count; ++i) {
        if (!list->rows[i].enabled) continue;
        enabled=true;
        if (!list->rows[i].prepared) prepare=true;
    }
    if (!enabled) { ok=true; goto done; }
    IzSwitchArchivePreview info;
    if (!iz_switch1_member_preview(source,request->reader_path,request->member,false,false,NULL,&info) || info.title!=game) {
        snprintf(error,capacity,"Could not verify the selected game version for DLC. Check Updates & DLC.");
        goto done;
    }
    if (!info.update_version) { ok=true; goto done; }
    list->version_known=true;
    list->version=info.update_version;
    uint32_t required=0;
    if (!iz_dlc_catalog(data,game,catalog,&required)) {
        snprintf(error,capacity,"Could not verify prepared DLC. Turn the affected add-on off in Updates & DLC.");
        goto done;
    }
    if (required>list->version) {
        snprintf(error,capacity,"Enabled DLC needs a newer game update. Enable the update or turn the DLC off.");
        goto done;
    }
    if (prepare) {
        if (!iz_dlc_prepare(list,data,extract_package,request,error,capacity)) goto done;
        if (!iz_dlc_catalog(data,game,catalog,&required) || !catalog->count || required>list->version) {
            snprintf(error,capacity,"Could not verify the prepared DLC. Check the SD card and retry.");
            goto done;
        }
    }
    ok=true;
done:
    free(list);
    return ok;
}
#endif
