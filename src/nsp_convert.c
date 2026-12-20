// SPDX-License-Identifier: GPL-2.0-only
#include "nsp_convert.h"
#ifdef IZ_DIRECT_ENGINE
#include "checked_file_io.h"
#include "switch1/archive_remove.h"
#include <strings.h>

extern bool iz_layered_free_space(uint64_t *);

#ifndef BR_NSP_LIMIT
#define BR_NSP_LIMIT UINT32_MAX
#define BR_NSP_PART (UINT64_C(2)<<30)
#endif

static bool fail(BrNspPlan *p,const char *reason) {
    if (!p->error[0]) snprintf(p->error,sizeof p->error,"%s",reason);
    return false;
}

// FAT timestamps alone cannot identify a replacement of the same size.
static bool sample_archive(IzSwitchArchive *a,uint64_t size,unsigned char out[32]) {
    unsigned char block[4096];
    size_t n=size>sizeof block ? sizeof block : (size_t)size;
    Digest hash={0};
    bool ok=digest_begin(&hash) && iz_archive_read(a,0,block,n) && digest_add(&hash,block,n) &&
        iz_archive_read(a,size-n,block,n) && digest_add(&hash,block,n) && digest_end(&hash,out);
    digest_discard(&hash);
    return ok;
}

static IzSwitchArchive *checked_source(const BrNspFile *f) {
    IzSwitchArchive *a=iz_archive_create(f->source);
    unsigned char sample[32];
    bool ok=a && a->stamp==f->stamp && iz_archive_size(a)==f->size &&
        sample_archive(a,f->size,sample) && !memcmp(sample,f->sample,sizeof sample);
    if (ok) return a;
    iz_archive_destroy(a);
    return NULL;
}

static bool source_ok(const BrNspFile *f) {
    IzSwitchArchive *a=checked_source(f);
    if (!a) return false;
    iz_archive_destroy(a);
    return true;
}

static bool read_package(void *a,uint64_t offset,void *buf,size_t size) {
    return iz_archive_read(a,offset,buf,size);
}

static bool check_output(BrNspFile *f) {
    IzSwitchArchive *a=iz_archive_create(f->first);
    size_t n=f->package.header_size;
    void *head=malloc(n);
    unsigned char digest[32],sample[32];
    Digest hash={0};
    bool ok=a && head && n && iz_archive_size(a)==f->package.bytes &&
        (!f->result_stamp || f->result_stamp==a->stamp) &&
        iz_archive_check_pfs0(read_package,a,f->package.bytes) && iz_archive_read(a,0,head,n) &&
        digest_begin(&hash) && digest_add(&hash,head,n) && digest_end(&hash,digest) &&
        !memcmp(digest,f->package.header,sizeof digest) &&
        sample_archive(a,f->package.bytes,sample) &&
        (!f->result_stamp || !memcmp(f->result_sample,sample,sizeof sample));
    if (ok) {
        f->result_stamp=a->stamp;
        memcpy(f->result_sample,sample,sizeof sample);
    }
    digest_discard(&hash);
    free(head);
    iz_archive_destroy(a);
    return ok;
}

// Return the path of the logical archive, including the folder for a browser split.
static size_t logical_path(const char *path) {
    size_t n=0;
    if (!iz_archive_kind(path,&n) || n<4 || strlen(path)>=512) return 0;
    const char *leaf=strrchr(path,'/');
    if (path[n] && leaf) {
        size_t len=n-(size_t)(leaf+1-path);
        const char *parent=leaf;
        while (parent>path && parent[-1]!='/') --parent;
        if ((size_t)(leaf-parent)==len && !strncasecmp(parent,leaf+1,len)) n=leaf-path;
    }
    return n;
}

static bool part_path(const BrNspFile *f,const char *root,unsigned part,char path[512]) {
    const char *leaf=strrchr(f->target,'/');
    if (!leaf || !part || part>NUP_PART_LIMIT) return false;
    int n=f->split ? snprintf(path,512,"%s/%s.%03u",root,leaf+1,part) : snprintf(path,512,"%s",root);
    return n>0 && n<512;
}

static bool plan_file(BrNspPlan *p,BrNspFile *f,const char *path,uint64_t title,const char *keys) {
    size_t n=logical_path(path);
    if (!n || strncmp(path,"sdmc:/",6)) return fail(p,"Select an archive on microSD.");
    strcpy(f->source,path);
    strcpy(f->first,path);
    bool patch=f==&p->update;
    bool named=patch && p->game.target[0] && n>11 && !strncasecmp(path+n-11,".update.",8);
    if (!named && iz_archive_kind(path,NULL)!=IZ_ARCHIVE_NSZ) return true;
    if (named) {
        int len=snprintf(f->target,sizeof f->target,"%s.update.nsp",p->game.target);
        if (len<0 || len>=512) return fail(p,"The update name is too long.");
    } else {
        memcpy(f->target,path,n-4);
        strcpy(f->target+n-4,".nsp");
    }
    IzSwitchArchive *a=iz_archive_create(path);
    if (!a) return fail(p,"Check that all NSZ parts are present.");
    f->stamp=a->stamp;
    f->size=iz_archive_size(a);
    bool sampled=sample_archive(a,f->size,f->sample);
    iz_archive_destroy(a);
    if (!sampled) return fail(p,"Could not read the original archive.");
    f->package=(BrNspRequest){.title=title,.patch=patch};
    if (!iz_switch1_nsp_stream(path,keys,&f->package,p->error) || !source_ok(f))
        return fail(p,"Could not measure the archive. Check the game and update files.");
    uint64_t bytes=f->package.bytes;
    if (!bytes || bytes>BR_NSP_PART*NUP_PART_LIMIT) return fail(p,"Unsupported NSP size.");
    f->split=bytes>BR_NSP_LIMIT;
    int found=iz_archive_find(f->target,f->first);
    if (found) {
        if (found<0 || !check_output(f))
            return fail(p,"A different or incomplete NSP already exists. No files were replaced.");
        f->existing=true;
        return true;
    }
    if (!part_path(f,f->target,1,f->first) || strlen(f->first)>480)
        return fail(p,"Shorten the archive name before creating the NSP.");
    p->required+=bytes;
    return true;
}

bool br_nsp_plan(BrNspPlan *p,const char *source,const char *update,uint64_t title,const char *keys) {
    memset(p,0,sizeof *p);
    if (!plan_file(p,&p->game,source,title,keys)) return false;
    if (p->game.package.title) title=p->game.package.title;
    if (*update && !plan_file(p,&p->update,update,title,keys)) return false;
    if (p->game.target[0] && p->update.target[0] && p->update.package.version<=p->game.package.version)
        return fail(p,"This update is not newer than the base game. Check Updates & DLC.");
    p->space_known=!p->required || iz_layered_free_space(&p->available);
    return true;
}

typedef struct {
    BrNspFile *file;
    char pending[512];
    int fd;
    Digest digest;
    unsigned parts;
    uint64_t bytes;
    BrNspProgress progress;
    void *context;
} Sink;

static bool flush_part(Sink *s) {
    int fd=s->fd;
    s->fd=-1;
    if (fd<0) return true;
    bool ok=fsync(fd)==0;
    return close(fd)==0 && ok;
}

static bool write_chunk(void *context,const void *data,size_t bytes) {
    Sink *s=context;
    BrNspFile *f=s->file;
    uint64_t limit=f->split ? BR_NSP_PART : BR_NSP_LIMIT;
    if (bytes>f->package.bytes-s->bytes || !digest_add(&s->digest,data,bytes)) return false;
    while (bytes) {
        if (s->fd<0) {
            char path[512];
            if (!part_path(f,s->pending,s->parts+1,path)) return false;
            int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0666);
            if (fd<0) return false;
            ++s->parts;
            s->fd=fd;
        }
        uint64_t room=limit-s->bytes%limit;
        size_t n=bytes>room ? (size_t)room : bytes;
        // Both directions use the producer's large blocks directly.
        ssize_t written=write(s->fd,data,n);
        if (written<0 && errno==EINTR) continue;
        if (written<=0) return false;
        n=(size_t)written;
        s->bytes+=n;
        bytes-=n;
        data=(const unsigned char *)data+n;
        if (n==room && !flush_part(s)) return false;
        if (!s->progress(s->context,f->package.patch ? "Writing update" : "Writing game",s->bytes,f->package.bytes)) return false;
    }
    return true;
}

static bool verify_parts(Sink *s,const unsigned char expected[32]) {
    if (!s->progress(s->context,s->file->package.patch ? "Checking update" : "Checking game",0,s->bytes)) return false;
    size_t chunk=2*1024*1024;
    unsigned char *buf=malloc(chunk), actual[32];
    if (!buf) { chunk=256*1024; buf=malloc(chunk); }
    uint64_t verified=0;
    bool ok=buf && digest_begin(&s->digest);
    for (unsigned part=1;ok && part<=s->parts;++part) {
        char path[512];
        if (!part_path(s->file,s->pending,part,path)) { ok=false; break; }
        int input=open(path,O_RDONLY|O_NOFOLLOW);
        if (input<0) { ok=false; break; }
        uint64_t left=s->bytes-verified;
        if (s->file->split && left>BR_NSP_PART) left=BR_NSP_PART;
        while (left && ok) {
            size_t n=left>chunk ? chunk : (size_t)left;
            ssize_t got=read(input,buf,n);
            if (got<0 && errno==EINTR) continue;
            if (got<=0) { ok=false; break; }
            ok=digest_add(&s->digest,buf,(size_t)got);
            left-=(size_t)got;
            verified+=(size_t)got;
            if (ok) ok=s->progress(s->context,s->file->package.patch ? "Checking update" : "Checking game",verified,s->bytes);
        }
        if (ok && read(input,buf,1)!=0) ok=false;
        if (close(input)) ok=false;
    }
    free(buf);
    return ok && verified==s->bytes && digest_end(&s->digest,actual) && !memcmp(actual,expected,32);
}

static bool convert(BrNspPlan *p,BrNspFile *f,const char *keys,BrNspProgress progress,void *context) {
    if (!f->target[0]) return true;
    if (!source_ok(f)) return fail(p,"The original archive changed. Select the game again.");
    if (f->existing) return check_output(f) || fail(p,"The existing NSP changed. Select the game again.");
    if (!progress(context,f->package.patch ? "Writing update" : "Writing game",0,f->package.bytes)) return false;
    Sink s={.fd=-1,.file=f,.progress=progress,.context=context};
    int len=snprintf(s.pending,sizeof s.pending,"%s.brerun-pending",f->target);
    // An interrupted session may still own its pending file. Never claim it.
    for (unsigned i=1;i<=16 && len>0 && len<512 && present(s.pending);++i)
        len=snprintf(s.pending,sizeof s.pending,"%s.%u.brerun-pending",f->target,i);
    if (len<0 || len>=512 || present(f->target) || (f->split && mkdir(s.pending,0777)))
        return fail(p,"The NSP destination is busy or unavailable. The original was kept.");
    BrNspRequest req=f->package;
    req.context=&s;
    req.write=write_chunk;
    unsigned char expected[32];
    bool ok=digest_begin(&s.digest) && iz_switch1_nsp_stream(f->source,keys,&req,p->error);
    if (!flush_part(&s)) ok=false;
    ok=ok && s.bytes==f->package.bytes && !memcmp(req.header,f->package.header,32) &&
        digest_end(&s.digest,expected) && verify_parts(&s,expected) && source_ok(f) &&
        progress(context,"Finishing NSP",s.bytes,s.bytes) && publish(s.pending,f->target,f->split);
    digest_discard(&s.digest);
    if (!ok) {
        for (unsigned i=1;i<=s.parts;++i) {
            char path[512];
            if (part_path(f,s.pending,i,path)) unlink(path);
        }
        if (f->split) rmdir(s.pending);
        return fail(p,"Could not create and verify the NSP. The original archive was kept.");
    }
    f->verified=check_output(f);
    return f->verified || fail(p,"Could not reopen the NSP. The original archive was kept.");
}

bool br_nsp_write(BrNspPlan *p,const char *keys,BrNspProgress progress,void *context) {
    uint64_t available;
    if (p->required && (!iz_layered_free_space(&available) || available<p->required))
        return fail(p,"Not enough free space on microSD or the card is unavailable.");
    if (!convert(p,&p->update,keys,progress,context) || !convert(p,&p->game,keys,progress,context)) return false;
    if ((p->game.verified || (p->update.verified && !p->game.target[0])) &&
        !iz_archive_copy_update_settings_for(p->member,p->game.source,p->game.first,
            p->update.source,p->update.first))
        return fail(p,"NSP created. Check its update settings before launching. The original was kept.");
    p->finished=true;
    return true;
}

bool br_nsp_remove_source(BrNspPlan *p) {
    const bool game=br_nsp_original(&p->game), update=br_nsp_original(&p->update);
    if (!p->finished || (!game && !update)) return false;

    // Check the whole selection before unlinking anything. Never discover
    // extra files by title, including disabled patches and other revisions.
    if ((game && !package_path_safe(p->game.source)) ||
        (update && !package_path_safe(p->update.source)) ||
        (p->game.target[0] && !check_output(&p->game)) ||
        (p->update.target[0] && !check_output(&p->update))) return false;
    IzSwitchArchive *base=game ? checked_source(&p->game) : NULL;
    IzSwitchArchive *patch=update ? checked_source(&p->update) : NULL;
    bool ok=(!game || base) && (!update || patch);
    if (ok && patch) ok=remove_reviewed_parts(patch);
    if (ok && base) ok=remove_reviewed_parts(base);
    iz_archive_destroy(patch);
    iz_archive_destroy(base);
    return ok;
}
#endif
