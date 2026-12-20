// SPDX-License-Identifier: GPL-2.0-only
#include "nsp_convert.h"

// Rebuild only the PFS0 container. The existing reader supplies each NCA's
// original stored bytes. Keep all other members, including control and metadata.
static bool br_nsp_package(IzNszImport *job, Pkg *pkg, IzSwitchArchive *input) {
    BrNspRequest *r=job->preview->conversion;
    int type=r->patch ? META_PATCH : META_APPLICATION;
    const PkgMeta *meta=pkg_meta(pkg,type,0);
    uint64_t game=meta ? (r->patch ? meta->other_id : meta->title_id) : 0;
    if (game>>56!=1 || (r->title && r->title!=game) || pkg_meta(pkg,type,1) ||
        pkg->count<1 || pkg->count>PKG_MAX_ENTRIES)
        return error(job,"Check the game and update IDs before creating an NSP.");
    r->title=game;
    r->version=meta->version;
    uint32_t count=pkg->count, names=0;
    uint64_t sizes[PKG_MAX_ENTRIES], total=0;
    const size_t table=16+24*count;
    unsigned char *header=calloc(1,table+64*count+16);
    unsigned char *buffer=NULL;
    if (!header) return error(job,"Not enough memory for the NSP file list.");
    bool ok=false;
    memcpy(header,"PFS0",4);
    memcpy(header+4,&count,4);
    for (unsigned i=0;i<count;++i) {
        const PkgEntry *e=pkg->entries+i;
        size_t len=strnlen(e->name,sizeof e->name);
        if (!len || len>=sizeof e->name || strpbrk(e->name,"/\\:") ||
            !strcmp(e->name,".") || !strcmp(e->name,"..")) goto done;
        char *name=(char *)header+table+names;
        memcpy(name,e->name,len+1);
        sizes[i]=e->size;
        if (e->ncz) {
            if (len<36 || strcasecmp(name+len-4,".ncz")) goto done;
            memcpy(name+len-4,".nca",4);
            Nca file={0};
            if (!nca_open(pkg,i,&file,job->error,sizeof job->error)) goto done;
            sizes[i]=file.size;
            nca_close(&file);
        }
        for (const char *old=(const char *)header+table;old<name;old+=strlen(old)+1)
            if (!strcasecmp(old,name)) goto done;
        if (sizes[i]>UINT64_MAX-total) goto done;
        unsigned char *row=header+16+24*i;
        memcpy(row,&total,8);
        memcpy(row+8,&sizes[i],8);
        memcpy(row+16,&names,4);
        names+=len+1;
        total+=sizes[i];
    }
    names+=(16-(table+names)%16)%16;
    memcpy(header+8,&names,4);
    r->header_size=table+names;
    if (total>UINT64_MAX-r->header_size) goto done;
    r->bytes=total+r->header_size;
    fsha256(header,r->header_size,r->header);
    if (!r->write) { ok=true; goto done; }
    size_t chunk=1024*1024;
    buffer=malloc(chunk);
    if (!buffer) { chunk=256*1024; buffer=malloc(chunk); }
    if (!buffer || !r->write(r->context,header,r->header_size)) goto done;
    for (unsigned i=0;i<count;++i) {
        const PkgEntry *e=pkg->entries+i;
        Nca file={0};
        FastSha256 hash;
        if (e->ncz) {
            if (!nca_open(pkg,i,&file,job->error,sizeof job->error)) goto done;
            fsha256_init(&hash);
        }
        bool copied=true;
        for (uint64_t pos=0;pos<sizes[i];) {
            size_t n=sizes[i]-pos>chunk ? chunk : (size_t)(sizes[i]-pos);
            bool read=e->ncz ? nca_read_raw(&file,pos,buffer,n) :
                               iz_archive_read(input,e->offset+pos,buffer,n);
            if (!read || !r->write(r->context,buffer,n)) { copied=false; break; }
            if (e->ncz) fsha256_update(&hash,buffer,n);
            pos+=n;
        }
        if (e->ncz) {
            unsigned char digest[32];
            fsha256_final(&hash,digest);
            nca_close(&file);
            char id[33];
            for (int j=0;j<16;++j) snprintf(id+2*j,3,"%02x",(unsigned)digest[j]);
            if (copied && strncasecmp(id,e->name,32)) {
                error(job,"Expanded content failed its checksum. The NSZ was kept.");
                goto done;
            }
        }
        if (!copied) goto done;
    }
    ok=true;
done:
    free(buffer);
    free(header);
    return ok;
}
