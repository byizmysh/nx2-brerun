// SPDX-License-Identifier: GPL-2.0-only
// Historical TSV exports have no title binding. Keep them readable on PC,
// and require complete, tagged LayeredFS exports under /BreRun/exports.
// Separate user-provided imports are reviewed under /BreRun/imports.
#define EXPORTS "sdmc:/BreRun/exports"
#define RECEIPT "BreRun-slot.txt"

static bool folder_leaf(const char *s) {
    return strlen(s)==27 && !strncmp(s,"slot-",5) && s[5]>='1' && s[5]<='9' && s[6]=='-' &&
        strspn(s+7,"0123456789")==8 && s[15]=='-' && strspn(s+16,"0123456789")==6 &&
        !strncmp(s+22,"Z-",2) && strspn(s+24,"0123456789")==3;
}

#include "save_direct_dav.inc"

static bool folder_receipt(const char *source,uint64_t title,const char *leaf,const char *digest,bool write) {
    char path[PATH_SIZE], data[160], readback[160];
    if (!folder_leaf(leaf) || !join(path,source,RECEIPT)) return false;
    int n=snprintf(data,sizeof data,"BreRun LayeredFS v1\n%016" PRIx64 "\n%s\n%s\n",title,leaf,digest);
    if (n<=0 || n>=(int)sizeof data) return false;
    if (write) {
        FILE *f=fopen(path,"wbx");
        if (!f) return false;
        bool ok=fwrite(data,1,n,f)==(size_t)n && !fflush(f) && !fsync(fileno(f));
        if (fclose(f) || !ok) return false;
    }
    FILE *f=snapshot_open_read(path);
    if (!f) return false;
    bool ok=fread(readback,1,sizeof readback,f)==(size_t)n && !ferror(f) && !memcmp(readback,data,n);
    return !fclose(f) && ok;
}

static bool write_folder_receipt(const char *stage,const char *source,uint64_t title,const char *leaf) {
    ExportInventory list={0};
    char digest[65];
    unsigned char *buf=malloc(BUFFER_SIZE);
    bool ok=buf && capture_export_inventory(&list,stage,source) && exact_save_root(stage,&list,1) &&
        inventory_digest(stage,&list,buf,digest) && folder_receipt(stage,title,leaf,digest,true);
    free_export_inventory(&list);
    free(buf);
    return ok;
}

static bool folder_root(char path[PATH_SIZE],uint64_t title) {
    if ((title&0xfff) || ((title>>56)!=1 && (title>>56)!=4)) return false;
    snprintf(path,PATH_SIZE,EXPORTS "/%016" PRIx64,title);
    return return_directory("sdmc:/BreRun") && return_directory(EXPORTS) && return_directory(path);
}

static bool folder_source(const IzSaveFolder *folder,char path[PATH_SIZE]) {
    char root[PATH_SIZE];
    return folder_leaf(folder->leaf) && folder_root(root,folder->title) &&
        join(path,root,folder->leaf) && return_directory(path);
}

static int newest_folder(const void *a,const void *b) {
    int by_time=strcmp((const char *)b+7,(const char *)a+7);
    return by_time ? by_time : strcmp(b,a);
}

static bool folder_select(IzSaveFolder *folder,uint64_t title,unsigned index,unsigned slot) {
    char root[PATH_SIZE], path[PATH_SIZE], receipt[PATH_SIZE];
    uint64_t remaining;
    memset(folder,0,sizeof *folder);
    if (!folder_root(root,title)) return false;
    DIR *d=iz_open_save_directory(root,&remaining);
    if (!d) return false;
    char (*names)[32]=NULL;
    unsigned count=0;
    bool ok=true;
    while (ok) {
        const struct dirent *e=iz_next_save_entry(d,&remaining,&ok);
        if (!e) break;
        if (!folder_leaf(e->d_name) || (slot && e->d_name[5]!=(char)('0'+slot))) continue;
        struct stat st;
        if (!join(path,root,e->d_name) || !return_directory(path) || !join(receipt,path,RECEIPT)) { ok=false; break; }
        if (lstat(receipt,&st)) { if (errno!=ENOENT) ok=false; continue; }
        if (!S_ISREG(st.st_mode) || count>=4096) { ok=false; break; }
        if (!(count%32)) {
            void *more=realloc(names,(count+32)*sizeof *names);
            if (!more) { ok=false; break; }
            names=more;
        }
        strcpy(names[count++],e->d_name);
    }
    if (closedir(d)) ok=false;
    if (ok && count) {
        qsort(names,count,sizeof *names,newest_folder);
        folder->title=title;
        folder->count=count;
        folder->index=index%count;
        strcpy(folder->leaf,names[folder->index]);
    }
    free(names);
    return ok && count;
}

static bool folder_measure(IzSaveFolder *folder,const ExportInventory *list,uint64_t block,bool *files) {
    folder->bytes=folder->profiles=0;
    folder->blocks=2;
    folder->device=false;
    bool ok=true;
    *files=false;
    for (size_t i=0;ok && i<list->count;++i) {
        const ExportEntry *e=list->entries+i;
        if (!strchr(e->relative,'/')) {
            if (!strcmp(e->relative,"device")) folder->device=true;
            else {
                if (folder->profiles>=8) { ok=false; break; }
                for (unsigned j=0;j<folder->profiles;++j)
                    if (!strcasecmp(folder->users[j],e->relative)) ok=false;
                strcpy(folder->users[folder->profiles++],e->relative);
            }
        }
        uint64_t bytes=(uint64_t)e->size;
        uint64_t blocks=e->directory ? 1 : bytes/block+(bytes%block!=0);
        if (!e->directory) *files=true;
        if (bytes>UINT64_MAX-folder->bytes || blocks>UINT64_MAX-folder->blocks) ok=false;
        else { folder->bytes+=bytes; folder->blocks+=blocks; }
    }
    return ok;
}

#include "save_external.inc"

bool iz_folder_select(IzSaveFolder *folder,uint64_t title,unsigned index) {
    char path[PATH_SIZE];
    bool lfs=external_source(title,false,path), direct=external_source(title,true,path);
    unsigned extra=(unsigned)lfs+(unsigned)direct;
    bool found=folder_select(folder,title,index>=extra ? index-extra : 0,0);
    if (!extra) return found;
    unsigned count=folder->count+extra;
    index%=count;
    if (index<extra) {
        *folder=(IzSaveFolder){.title=title,.external=true,.direct=!lfs || index!=0};
        strcpy(folder->leaf,folder->direct ? "save/" : "lfs-save/");
    }
    folder->index=index;
    folder->count=count;
    return true;
}

static bool inspect_tagged_folder(IzSaveFolder *folder,uint64_t block,const char *source,const atomic_bool *stop) {
    char target[PATH_SIZE], report[PATH_SIZE];
    if (!iz_game_slot_path(folder->root,folder->slot,target,sizeof target) ||
        !join(report,source,"BreRun-files.tsv")) return false;
    ExportInventory list={0};
    unsigned char *buf=malloc(BUFFER_SIZE);
    bool ok=buf && capture_export_inventory(&list,source,target) && exact_save_root(source,&list,2);
    FILE *f=ok ? snapshot_open_read(report) : NULL;
    ok=f && report_rows(f,&list,false);
    if (f && fclose(f)) ok=false;
    bool files=false;
    if (ok) ok=folder_measure(folder,&list,block,&files);
    ok=ok && files && inventory_digest_checked(source,&list,buf,folder->digest,stop) &&
        folder_receipt(source,folder->title,folder->leaf,folder->digest,false);
    free_export_inventory(&list);
    free(buf);
    return ok;
}

bool iz_folder_inspect(IzSaveFolder *folder,uint64_t block) {
    if (folder->external) return external_inspect(folder,block);
    if (folder->direct) return direct_dav_inspect(folder,block);
    char source[PATH_SIZE];
    return block && folder_source(folder,source) && inspect_tagged_folder(folder,block,source,NULL);
}

bool iz_folder_copy(const IzSaveFolder *folder,const char *stage,bool verify) {
    if (folder->external) return external_copy(folder,stage,verify);
    if (folder->direct) return direct_dav_copy(folder,stage,verify);
    char source[PATH_SIZE],target[PATH_SIZE];
    if (!folder_source(folder,source) || !iz_game_slot_path(folder->root,folder->slot,target,sizeof target) ||
        !folder_receipt(source,folder->title,folder->leaf,folder->digest,false)) return false;
    unsigned char *buf=malloc(2*BUFFER_SIZE);
    bool files=false;
    bool ok=buf && snapshot_accounts_for_layout(target,source,stage,buf,buf+BUFFER_SIZE,!verify,&files,NULL) && files;
    if (ok && verify) {
        ExportInventory list={0};
        char digest[65];
        ok=capture_export_inventory(&list,stage,target) && exact_save_root(stage,&list,0) &&
            inventory_digest(stage,&list,buf,digest) && !strcmp(digest,folder->digest);
        free_export_inventory(&list);
    }
    free(buf);
    return ok;
}
IzSaveBackupResult iz_folder_probe(IzSaveFolder *folder,uint64_t block,bool *same) {
    char source[PATH_SIZE],parent[PATH_SIZE];
    struct stat st;
    *same=false;
    if (!block || !iz_game_slot_path(folder->root,folder->slot,source,sizeof source))
        return IZ_SAVE_BACKUP_ERROR;
    if (lstat(source,&st)) return errno==ENOENT ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
    if (!S_ISDIR(st.st_mode) || !return_parent(source,parent) || !iz_save_slot_committed(source) ||
        iz_save_snapshot_unconfirmed(source)) return IZ_SAVE_BACKUP_ERROR;
    ExportInventory list={0};
    unsigned char *buf=malloc(BUFFER_SIZE);
    bool ok=buf && return_digest(source,&list,buf,folder->digest);
    bool files=false;
    uint64_t report=16;
    if (ok) ok=folder_measure(folder,&list,block,&files);
    for (size_t i=0;ok && i<list.count;++i) {
        char row[EXPORT_ROW_SIZE];
        report+=export_row(list.entries+i,row);
    }
    free_export_inventory(&list);
    free(buf);
    uint64_t extra=4+report/block+(report%block!=0); // Receipt and any new parent folders.
    if (!ok || extra>UINT64_MAX-folder->blocks) return IZ_SAVE_BACKUP_ERROR;
    folder->blocks+=extra;
    if (!files) return IZ_SAVE_BACKUP_EMPTY;
    IzSaveFolder previous;
    if (folder_select(&previous,folder->title,0,folder->slot)) {
        previous.slot=folder->slot;
        strcpy(previous.root,folder->root);
        *same=iz_folder_inspect(&previous,block) && !strcmp(previous.digest,folder->digest);
    }
    return IZ_SAVE_BACKUP_DONE;
}
#undef EXPORTS
#undef RECEIPT
