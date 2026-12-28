// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <unistd.h>

// A session peak is an observation, never a minimum launch requirement.
// Keep two alternating records on FAT so a torn update has a fallback.
#define BR_GRAPHICS_NOTICE "direct-graphics-notice.bin"
typedef struct {
    uint64_t title, serial;
    uint32_t limit_kib, peak_kib, failed, version;
    char build[65];
    uint8_t video_stalled, reserved[2]; // Reuse a zero byte of v1. No extra file.
    uint32_t checksum;
} BrGraphicsRecord;
#ifdef __cplusplus
static_assert(sizeof(BrGraphicsRecord)==104,"Direct graphics record size");
#else
_Static_assert(sizeof(BrGraphicsRecord)==104,"Direct graphics record size");
#endif
static inline uint32_t br_graphics_checksum(const BrGraphicsRecord *r) {
    const unsigned char *p=(const unsigned char *)r;
    uint32_t h=2166136261u;
    for (size_t i=0;i<offsetof(BrGraphicsRecord,checksum);++i) h=(h^p[i])*16777619u;
    return h;
}
static inline bool br_graphics_valid(const BrGraphicsRecord *r) {
    if (r->version!=1 || !r->serial || (r->title>>56)!=1 || (r->title&4095) ||
        !r->limit_kib || r->limit_kib>16384u*1024 || r->peak_kib>r->limit_kib ||
        r->video_stalled>1 || (r->video_stalled && r->limit_kib-r->peak_kib>4096) ||
        r->failed>1 || (r->failed && r->peak_kib!=r->limit_kib) || r->build[64] ||
        r->checksum!=br_graphics_checksum(r)) return false;
    size_t n=strspn(r->build,"0123456789abcdefABCDEF");
    return n>=16 && !(n&1) && !r->build[n];
}
static inline bool br_graphics_read(const char *file,BrGraphicsRecord *r) {
    struct stat s;
    if (lstat(file,&s) || !S_ISREG(s.st_mode) || s.st_size!=(off_t)sizeof *r) return false;
    FILE *f=fopen(file,"rb");
    if (!f) return false;
    bool ok=fread(r,1,sizeof *r,f)==sizeof *r && fgetc(f)==EOF && !ferror(f);
    return !fclose(f) && ok && br_graphics_valid(r);
}
static inline bool br_graphics_write(const char *file,const BrGraphicsRecord *r) {
    struct stat s;
    if (!br_graphics_valid(r) || (lstat(file,&s) ? errno!=ENOENT : !S_ISREG(s.st_mode))) return false;
    FILE *f=fopen(file,"wb");
    if (!f) return false;
    bool ok=fwrite(r,1,sizeof *r,f)==sizeof *r && !fflush(f) && !fsync(fileno(f));
    return !fclose(f) && ok;
}
static inline bool br_graphics_path(const char *data,unsigned i,char path[768]) {
    int n=snprintf(path,768,"%s/direct-graphics.%u",data,i);
    return n>0 && n<768;
}
static inline bool br_graphics_latest(const char *data,uint64_t title,BrGraphicsRecord *r) {
    char path[768];
    *r=(BrGraphicsRecord){0};
    for (unsigned i=0;i<2;++i) {
        BrGraphicsRecord next;
        if (br_graphics_path(data,i,path) && br_graphics_read(path,&next) &&
            (next.serial&1)==i && next.title==title && next.serial>r->serial) *r=next;
    }
    return r->serial!=0;
}
static inline bool br_graphics_publish(const char *data,BrGraphicsRecord *r) {
    BrGraphicsRecord copy=*r;
    copy.serial++;
    copy.checksum=br_graphics_checksum(&copy);
    char path[768];
    if (!br_graphics_path(data,copy.serial&1,path) || !br_graphics_write(path,&copy)) return false;
    *r=copy;
    return true;
}
static inline bool br_graphics_consume(const char *file,const char *data,const BrGraphicsRecord *note) {
    BrGraphicsRecord current;
    // Ignore superseded, truncated or cross-title notices. Never take a path from disk.
    if (!br_graphics_valid(note) || !note->failed ||
        !br_graphics_latest(data,note->title,&current) || memcmp(&current,note,sizeof current)) return false;
    return !unlink(file);
}
