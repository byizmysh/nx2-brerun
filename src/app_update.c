// SPDX-License-Identifier: GPL-2.0-only
// Only the standard, explicitly selected BreRun installation is replaceable.
#include "release_check.h"
#include "layered/recovery_paths.h"
#include "checked_file_io.h"

#define PREVIOUS BR_ACTIVE_NRO ".previous-" IZ_NUP_VERSION
#define PACKAGE "nx2-brerun-v"
#define SUM_LIMIT 8192
#define BLOCK (256 * 1024)
static const char blocked[] = "Recovery pending. Restore the donor before updating.";
static const char changed[] = "The package changed. Check the update again.";
static const char restore[] = "Check nx2-brerun.nro and its .previous backup on the SD card.";
static const char canceled[] = "Update canceled. Your installed version is unchanged.";

static bool version_numbers(const char *s, unsigned v[4]) {
    if (!s || strnlen(s,16)>=16) return false;
    memset(v,0,4*sizeof *v);
    unsigned i=0;
    for (;;) {
        const char *p=s;
        while (*s>='0' && *s<='9') {
            if (s-p>=6 || (s!=p && *p=='0')) return false;
            v[i]=v[i]*10u+(unsigned)(*s++-'0');
        }
        if (p==s) return false;
        if (!*s) return i>=1 && (i!=3 || v[3]);
        if (*s=='.' && i<2) ++i;
        else if (*s=='-' && i>=1 && i<3) i=3;
        else return false;
        ++s;
    }
}

bool br_release_newer(const char *candidate, const char *current) {
    unsigned a[4],b[4];
    if (!version_numbers(candidate,a) || !version_numbers(current,b)) return false;
    for (unsigned i=0;i<4;i++) if (a[i]!=b[i]) return a[i]>b[i];
    return false;
}

static int hex_digit(char c) {
    if (c>='0' && c<='9') return c-'0';
    if (c>='a' && c<='f') return c-'a'+10;
    if (c>='A' && c<='F') return c-'A'+10;
    return -1;
}

// Exact SHA256SUMS records. The path is synthesized locally, never taken from the file.
bool br_release_manifest(const char *data, size_t n, BrUpdate *out) {
    if (!data || !out || !n || n>SUM_LIMIT || memchr(data,0,n)) return false;
    BrUpdate result={0};
    while (n) {
        const char *e=memchr(data,10,n);
        size_t used=e ? (size_t)(e-data)+1 : n;
        size_t len=used-(e!=NULL);
        if (len && data[len-1]=='\r') --len;
        if (len) {
            if (len<71 || len>200 || data[64]!=' ' || (data[65]!=' ' && data[65]!='*')) return false;
            unsigned char hash[32];
            for (int i=0;i<32;++i) {
                int a=hex_digit(data[2*i]), b=hex_digit(data[2*i+1]);
                if (a<0 || b<0) return false;
                hash[i]=(unsigned char)((a<<4)|b);
            }
            const char *name=data+66;
            if (memchr(name,'/',len-66) || memchr(name,'\\',len-66)) return false;
            if (!memcmp(data+len-4,".nro",4)) {
                if (result.version[0] || len<=70+sizeof PACKAGE-1 ||
                    memcmp(name,PACKAGE,sizeof PACKAGE-1)) return false;
                size_t digits=len-70-(sizeof PACKAGE-1);
                if (digits>=sizeof result.version) return false;
                memcpy(result.version,name+sizeof PACKAGE-1,digits);
                unsigned v[4];
                if (!version_numbers(result.version,v)) return false;
                memcpy(result.sha,hash,sizeof hash);
            }
        }
        data+=used;
        n-=used;
    }
    if (!result.version[0]) return false;
    *out=result;
    return true;
}

static bool directory(const char *path) {
    struct stat s;
    return !lstat(path,&s) && S_ISDIR(s.st_mode);
}
static uint64_t length(const char *path) {
    struct stat s;
    return !lstat(path,&s) && S_ISREG(s.st_mode) && s.st_size>0 ? (uint64_t)s.st_size : 0;
}

static bool safe_now(void) {
    const char *records[]={IZ_LFS_RECORDS,IZ_SHARED_DATA "/.layered-language",
        KAIHEN_APP_ROOT "/.layered-language",IZ_LFS_JOURNAL ".tmp"};
    for (size_t i=0;i<sizeof records/sizeof *records;i++) if (present(records[i])) return false;
    return true;
}

static uint32_t word(const unsigned char *p) {
    uint32_t v;
    memcpy(&v,p,sizeof v);
    return v;
}

static bool read_at(FILE *f,uint64_t at,void *out,size_t bytes) {
    return !fseeko(f,(off_t)at,SEEK_SET) && fread(out,1,bytes,f)==bytes;
}

// Validate the standard BreRun release layout independently of its checksum.
static bool identity(const char *path, uint64_t size, const char *version) {
    if (size<0x5000 || size>BR_NRO_LIMIT || length(path)!=size) return false;
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    unsigned char h[128], label[0x300], ver[16], mod[4];
    uint64_t assets[7];
    bool ok=read_at(f,0,h,sizeof h) && !memcmp(h+16,"NRO0",4);
    uint64_t end=ok ? word(h+24) : 0;
    ok=ok && end>=4096 && end+sizeof assets<=size && word(h+4)<=end-4 &&
        read_at(f,word(h+4),mod,4) && !memcmp(mod,"MOD0",4);
    uint64_t off=0;
    for (unsigned i=32;ok && i<56;i+=8) {
        ok=word(h+i)==off && word(h+i+4)>0;
        off+=word(h+i+4);
    }
    ok=ok && off==end && read_at(f,end,assets,sizeof assets) &&
        assets[0]==UINT64_C(0x54455341) && assets[1]==sizeof assets &&
        assets[2] && assets[2]<=size-end-sizeof assets &&
        assets[3]==sizeof assets+assets[2] && assets[4]==0x4000 &&
        !assets[5] && !assets[6] && end+assets[3]+assets[4]==size;
    if (ok) {
        uint64_t nacp=end+assets[3];
        ok=read_at(f,nacp,label,sizeof label) && !memcmp(label,"NX2 BreRun",sizeof "NX2 BreRun") &&
            !memcmp(label+0x200,"IZMYSH",sizeof "IZMYSH") &&
            read_at(f,nacp+0x3060,ver,sizeof ver) && !memcmp(ver,version,strlen(version)+1);
    }
    return !fclose(f) && ok;
}

static bool stop(void *arg) {
    return atomic_load(&((BrReleaseRequest *)arg)->cancel);
}
static bool report(void *arg,uint64_t pos) {
    atomic_store(&((BrReleaseRequest *)arg)->done,pos);
    return true;
}

static bool matches(const char *path,const BrUpdate *pkg,BrReleaseRequest *r) {
    unsigned char sha[32];
    return identity(path,pkg->bytes,pkg->version) &&
        hash_file_watched(path,pkg->bytes,sha,r?stop:NULL,r?report:NULL,r) && !memcmp(pkg->sha,sha,32);
}

static const char *check_target(void) {
#ifdef IZ_BRERUN_TEST_INSTALL
    return "Updates are only available for the standard installation.";
#else
    if (!directory("sdmc:/switch") || !directory(KAIHEN_APP_ROOT) ||
        !identity(BR_ACTIVE_NRO,length(BR_ACTIVE_NRO),IZ_NUP_VERSION))
        return "Reopen the installed nx2-brerun.nro from the standard folder.";
    if (!safe_now()) return blocked;
    if (present(PREVIOUS)) return "Backup already exists. Move it to a safe place before updating.";
    return NULL;
#endif
}

// No renames until the staged file has been flushed, closed and independently verified.
static int stage_file(char path[144]) {
    for (unsigned i=0;i<16;++i) {
        snprintf(path,144,BR_ACTIVE_NRO ".installing-%u",i);
        int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
        if (fd>=0 || errno!=EEXIST) return fd;
    }
    return -1;
}

static bool stage_sd(BrReleaseRequest *r,const char *src,char path[144]) {
    FILE *f=fopen(src,"rb");
    if (!f) return false;
    int fd=stage_file(path);
    if (fd<0) { fclose(f); return false; }
    FILE *out=fdopen(fd,"wb");
    if (!out) close(fd);
    unsigned char *block=malloc(BLOCK);
    uint64_t pos=0;
    bool ok=block && out;
    while (ok && pos<r->offer.bytes) {
        size_t n=r->offer.bytes-pos>BLOCK?BLOCK:(size_t)(r->offer.bytes-pos);
        ok=!stop(r) && fread(block,1,n,f)==n && fwrite(block,1,n,out)==n;
        if (ok) { pos+=n; report(r,pos); }
    }
    free(block);
    ok=ok && fgetc(f)==EOF && !ferror(f);
    if (fclose(f)) ok=false;
    if (out && !durable_file(out)) ok=false;
    if (!ok) unlink(path);
    return ok;
}

static const char *commit_stage(BrReleaseRequest *r,const char *stage) {
    const char *reason=check_target();
    if (reason) return reason;
    BrUpdate original={.version=IZ_NUP_VERSION,.bytes=length(BR_ACTIVE_NRO)};
    if (!hash_file_interruptible(BR_ACTIVE_NRO,original.bytes,original.sha,stop,r))
        return "Could not read the installed NRO.";
    if (!safe_now()) return blocked;
    atomic_store(&r->phase,BR_SWITCHING);
    if (stop(r)) {
        if (matches(stage,&r->offer,NULL)) unlink(stage);
        return canceled;
    }

    // Commit may fail after a successful rename on SD. Confirm both paths.
    bool moved=publish(BR_ACTIVE_NRO,PREVIOUS,false);
    if (!moved && present(BR_ACTIVE_NRO)) {
        if (!matches(BR_ACTIVE_NRO,&original,NULL)) return restore;
        if (matches(stage,&r->offer,NULL)) unlink(stage);
        return "Could not create the backup. Check the SD card.";
    }
    // Keep the interval without a launchable name short. Do both full
    // readbacks only once the new name is in place.
    if (moved && safe_now() && publish(stage,BR_ACTIVE_NRO,false) && matches(BR_ACTIVE_NRO,&r->offer,NULL)) {
        if (!matches(PREVIOUS,&original,NULL)) return restore;
        atomic_store(&r->phase,BR_COMMITTED);
        return NULL;
    }
    if (!matches(PREVIOUS,&original,NULL)) return restore;
    // Never overwrite an unexpected file or discard a failed readback.
    bool unused=present(stage);
    if (!unused && present(BR_ACTIVE_NRO)) publish(BR_ACTIVE_NRO,stage,false);
    if (present(BR_ACTIVE_NRO) || !publish(PREVIOUS,BR_ACTIVE_NRO,false) ||
        !matches(BR_ACTIVE_NRO,&original,NULL)) return restore;
    // Only the unused copy can be removed. Keep any NRO moved aside during rollback.
    if (unused && matches(stage,&r->offer,NULL)) unlink(stage);
    return "Update failed. The previous NRO was restored and verified.";
}

static const char *check_space(uint64_t bytes) {
    struct statvfs space;
    if (statvfs(KAIHEN_APP_ROOT,&space)) return "Could not check free space on the SD card.";
    uint64_t block=space.f_frsize?space.f_frsize:space.f_bsize;
    if (!block || space.f_bavail <= (bytes+1048575)/block)
        return "Free space for one more copy of the NRO is required.";
    return NULL;
}

static const char *verify_stage(BrReleaseRequest *r,const char *path) {
    atomic_store(&r->phase,BR_VERIFYING);
    atomic_store(&r->done,0);
    const char *reason=matches(path,&r->offer,r)?commit_stage(r,path):changed;
    if (atomic_load(&r->phase)<BR_SWITCHING) unlink(path);
    if (stop(r) && atomic_load(&r->phase)<BR_SWITCHING) return canceled;
    return reason;
}

const char *br_update_remote(BrReleaseRequest *r, BrUpdateFetch fetch) {
    const char *reason=check_target();
    if (reason) return reason;
    if (r->task!=BR_FETCH || !fetch || !br_release_newer(r->offer.version,IZ_NUP_VERSION) ||
        r->offer.bytes<0x5000 || r->offer.bytes>BR_NRO_LIMIT) return changed;
    reason=check_space(r->offer.bytes);
    if (reason) return reason;
    if (stop(r)) return canceled;
    char path[144];
    int fd=stage_file(path);
    if (fd<0) return "Cannot create a temporary file in the application folder.";
    FILE *f=fdopen(fd,"wb");
    if (!f) { close(fd); unlink(path); return "Cannot write to the SD card."; }
    atomic_store(&r->phase,BR_DOWNLOADING);
    reason=fetch(r,f);
    if (!durable_file(f)) reason="Could not finish writing the download.";
    if (reason || stop(r)) { unlink(path); return stop(r)?canceled:reason; }
    return verify_stage(r,path);
}

static const char *sd_update(BrReleaseRequest *r) {
    const char *reason=check_target();
    if (reason) return reason;
    if (!directory(BR_UPDATE_ROOT)) return "Put the NRO and SHA256SUMS in the updates folder.";
    const char *sums=BR_UPDATE_ROOT "/SHA256SUMS";
    uint64_t count=length(sums);
    if (!count || count>SUM_LIMIT) return "Missing or invalid SHA256SUMS in the updates folder.";
    char data[SUM_LIMIT];
    FILE *f=fopen(sums,"rb");
    if (!f) return "Cannot read SHA256SUMS.";
    BrUpdate pkg;
    bool ok=fread(data,1,count,f)==count && fgetc(f)==EOF && !ferror(f);
    if (fclose(f) || !ok || !br_release_manifest(data,count,&pkg))
        return "Expected one BreRun NRO in SHA256SUMS.";
    if (!br_release_newer(pkg.version,IZ_NUP_VERSION)) return "The SD package is not newer than this version.";

    char source[144];
    snprintf(source,sizeof source,BR_UPDATE_ROOT "/" PACKAGE "%s.nro",pkg.version);
    pkg.bytes=length(source);
    if (!identity(source,pkg.bytes,pkg.version)) return "Missing or invalid BreRun NRO for this version.";
    if (r->task==BR_INSPECT) {
        if (!matches(source,&pkg,r)) return "NRO checksum mismatch or SD read error.";
        r->offer=pkg;
        return NULL;
    }
    if (r->task!=BR_INSTALL || strcmp(pkg.version,r->offer.version) ||
        pkg.bytes!=r->offer.bytes || memcmp(pkg.sha,r->offer.sha,32)) return changed;
    reason=check_space(pkg.bytes);
    if (reason) return reason;
    if (stop(r)) return canceled;
    atomic_store(&r->phase,BR_WRITING);
    char path[144];
    if (!stage_sd(r,source,path)) return "Could not save the update. Check free space and the SD card.";
    return verify_stage(r,path);
}

void br_update_local(void *arg) {
    BrReleaseRequest *r=arg;
    r->failure=stop(r)?canceled:sd_update(r);
    if (stop(r) && atomic_load(&r->phase)<BR_SWITCHING) r->failure=canceled;
    atomic_store(&r->finished,true);
}
