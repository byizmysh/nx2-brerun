// SPDX-License-Identifier: GPL-2.0-only
// Only archives exported by this feature are accepted. ZIP names are never
// joined to a live save path. Verify the title, complete tree, TSV and receipt
// under a private staging folder before making the export available to ZR.
#include <minizip/unzip.h>
#include <zlib.h>
#include <sys/statvfs.h>
#include <limits.h>

enum { BR_ZIP_FILES=16384 };
static bool save_zip_name(const char *name) {
    if (!*name || !strcmp(name,".") || !strcmp(name,"..") || strpbrk(name,":\\") ||
        (name[strlen(name)-1]=='.' || name[strlen(name)-1]==' ')) return false;
    for (const unsigned char *p=(const unsigned char *)name;*p;p++)
        if (*p<32 || *p==127) return false;
    return true;
}

static bool save_zip_extract(unzFile zip,const char *stage,IzSaveFolder *f,unsigned char *buf,const atomic_bool *stop) {
    unz_global_info64 info;
    if (unzGetGlobalInfo64(zip,&info)!=UNZ_OK || info.number_entry<(f->direct?1:3) ||
        info.number_entry>BR_ZIP_FILES || unzGoToFirstFile(zip)!=UNZ_OK) return false;
    uint64_t bytes=0;
    struct statvfs space;
    if (statvfs("sdmc:/",&space)) return false;
    uint64_t blocks=space.f_bavail, block=space.f_frsize ? space.f_frsize : space.f_bsize;
    if (!block || blocks<4) return false;
    blocks-=4;
    for (unsigned i=0;i<info.number_entry;++i) {
        char name[PATH_SIZE]={0},path[PATH_SIZE],parent[PATH_SIZE];
        unz_file_info64 file;
        if (atomic_load(stop) || (i && unzGoToNextFile(zip)!=UNZ_OK) ||
            unzGetCurrentFileInfo64(zip,&file,name,sizeof name,NULL,0,NULL,0)!=UNZ_OK ||
            file.size_filename>=sizeof name || strlen(name)!=file.size_filename ||
            (file.flag&1) || file.compression_method || file.compressed_size!=file.uncompressed_size ||
            file.uncompressed_size>UINT32_MAX-bytes || ((file.external_fa>>16)&0170000)==0120000) return false;
        bytes+=file.uncompressed_size;
        char *part=strchr(name,'/');
        if (!part) return false;
        *part++=0;
        if (!*part) return false;
        if (f->direct) {
            char prefix[56];
            snprintf(prefix,sizeof prefix,"%016" PRIX64 "-%s-",f->title,f->leaf);
            if (strncmp(name,prefix,45) || strlen(name)!=109 || strspn(name+45,"0123456789abcdef")!=64 ||
                (i && strcmp(f->digest,name+45))) return false;
            strcpy(f->digest,name+45);
        } else {
            if (!folder_leaf(name) || (i && strcmp(name,f->leaf))) return false;
            strcpy(f->leaf,name);
        }
        bool directory=part[strlen(part)-1]=='/';
        if (directory) part[strlen(part)-1]=0;
        uint64_t used=1+file.uncompressed_size/block;
        if (used>blocks) return false;
        blocks-=used;
        // Keep every created directory within the verifier and cleanup depth.
        unsigned depth=directory ? 1 : 0;
        strcpy(parent,stage);
        for (;;) {
            char *slash=strchr(part,'/');
            if (slash) *slash=0;
            if (!save_zip_name(part) || !join(path,parent,part)) return false;
            if (!slash) break;
            if (++depth>MAX_DEPTH || !return_directory(path)) return false; // parents must precede children
            strcpy(parent,path);
            part=slash+1;
        }
        if (directory) {
            if (file.uncompressed_size || mkdir(path,0777)) return false;
            continue;
        }
        if (unzOpenCurrentFile(zip)!=UNZ_OK) return false;
        FILE *out=fopen(path,"wbx");
        uint64_t left=file.uncompressed_size;
        bool ok=out!=NULL;
        while (ok && left && !atomic_load(stop)) {
            int n=unzReadCurrentFile(zip,buf,left<BUFFER_SIZE ? (unsigned)left : BUFFER_SIZE);
            if (n<=0 || (uint64_t)n>left || fwrite(buf,1,n,out)!=(size_t)n) ok=false;
            else left-=n;
        }
        if (!ok || left || unzReadCurrentFile(zip,buf,1)!=0 || fflush(out) || fsync(fileno(out))) ok=false;
        if (out && fclose(out)) ok=false;
        if (unzCloseCurrentFile(zip)!=UNZ_OK || !ok) return false;
    }
    return true;
}

static bool accept_save_zip(uint64_t title,const char *path,const atomic_bool *stop,
                            const char *expected_leaf,IzSaveFolder *review) {
    struct stat st;
    char root[PATH_SIZE],stage[PATH_SIZE],target[PATH_SIZE],parent[PATH_SIZE];
    if (!path || !stop || atomic_load(stop) || (title&0xfff) || ((title>>56)!=1 && (title>>56)!=4) ||
        !return_parent(path,parent) || lstat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 ||
        (uint64_t)st.st_size>UINT32_MAX) return false;
    unzFile zip=unzOpen64(path);
    if (!zip) return false;
    unsigned char *buf=malloc(BUFFER_SIZE);
    snprintf(root,sizeof root,"sdmc:/BreRun/exports/%016" PRIx64,title);
    IzSaveFolder f={.title=title,.slot=1};
    // Validation uses the same profile/device policy as the ordinary import.
    snprintf(f.root,sizeof f.root,"sdmc:/contents/%016" PRIx64,title);
    bool created=buf && ensure_save_folder("sdmc:/BreRun") && ensure_save_folder("sdmc:/BreRun/exports") &&
        ensure_save_folder(root) && create_staging_directory(stage,root,".zip-in-");
    bool ok=created && save_zip_extract(zip,stage,&f,buf,stop);
    free(buf);
    if (unzClose(zip)!=UNZ_OK) ok=false;
    if (!ok || atomic_load(stop) || (expected_leaf && strcmp(f.leaf,expected_leaf)) ||
        !join(target,root,f.leaf) || !inspect_tagged_folder(&f,1,stage,stop)) {
        if (created) clear_save_stage(stage);
        return false;
    }
    // A WebDAV round trip may find the original export still on this card.
    // Reuse it only after checking both inventories. Never replace an export.
    if (review && !lstat(target,&st)) {
        IzSaveFolder existing=f;
        bool matches=S_ISDIR(st.st_mode) && inspect_tagged_folder(&existing,1,target,stop) &&
            !strcmp(f.digest,existing.digest);
        if (!clear_save_stage(stage) || !matches || atomic_load(stop)) return false;
        *review=existing;
        return true;
    }
    if ((review && errno!=ENOENT) || !sync_prepared_save(stage,root) ||
        atomic_load(stop) || !publish_new_directory(stage,target)) {
        clear_save_stage(stage);
        return false;
    }
    if (!sync_save_directory(root)) return false;
    if (review) *review=f;
    return true;
}

bool iz_accept_save_zip(uint64_t title,const char *path,const atomic_bool *stop) {
    return accept_save_zip(title,path,stop,NULL,NULL);
}

#if defined(__SWITCH__) || defined(BR_SAVE_DAV)
static bool accept_direct_zip(const char *self,uint64_t title,const char *path,const atomic_bool *stop,
                              const char *leaf,IzSaveFolder *review) {
    IzSaveFolder f={.title=title,.direct=true};
    char target[PATH_SIZE],parent[PATH_SIZE],stage[PATH_SIZE];
    if (!direct_dav_leaf(leaf) || atomic_load(stop)) return false;
    strcpy(f.leaf,leaf);
    if (!iz_app_data_prepare(self) || !iz_game_data_path(self,title,f.root,sizeof f.root) ||
        !iz_game_layout_prepare(f.root) || !direct_dav_path(&f,true,target,parent) ||
        !create_staging_directory(stage,parent,".zip-in-")) return false;
    unzFile zip=unzOpen64(path);
    unsigned char *buf=malloc(BUFFER_SIZE);
    bool ok=zip && buf && save_zip_extract(zip,stage,&f,buf,stop);
    free(buf);
    if (zip && unzClose(zip)!=UNZ_OK) ok=false;
    // Only a complete Direct tree whose digest matches every member prefix
    // can enter Direct backups. An existing generation is never replaced.
    struct stat st;
    bool published=false;
    if (ok && !atomic_load(stop) && direct_matches(stage,f.digest) && !atomic_load(stop)) {
        if (!lstat(target,&st)) ok=S_ISDIR(st.st_mode) && direct_matches(target,f.digest);
        else {
            published=errno==ENOENT && sync_prepared_save(stage,parent) &&
                !atomic_load(stop) && publish_new_directory(stage,target);
            ok=published && sync_save_directory(parent);
        }
    } else ok=false;
    if (!published && !clear_save_stage(stage)) ok=false;
    if (!ok || atomic_load(stop)) return false;
    *review=f;
    return true;
}
#endif
