// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// Direct builds one RomFS per distinct DLC, ordered by index. Retain the
// full IDs, since aoc/0007 is a valid folder in many different games.
enum { BR_ADDON_MAX=128, BR_ADDON_REPORT_VERSION=1 };
enum { BR_ADDON_ABORTED, BR_ADDON_IMAGE_ERROR, BR_ADDON_MOD_ERROR,
       BR_ADDON_READY, BR_ADDON_OFF, BR_ADDON_MODS_OFF };
typedef struct {
    uint64_t id;
    uint32_t replaced, added;
} BrAddonResult;
typedef struct {
    uint64_t game, failed;
    BrAddonResult rows[BR_ADDON_MAX];
    uint32_t version, state, count, checksum;
} BrAddonReport;

static inline bool br_addon_matches(uint64_t game,uint64_t id) {
    return (game>>56)==1 && !(game&4095) && (id&4095) &&
        (id & ~UINT64_C(4095))==game+4096;
}

static inline uint32_t br_addon_checksum(const BrAddonReport *r) {
    uint32_t v=2166136261u;
    const unsigned char *p=(const unsigned char *)r;
    for (size_t i=0;i<offsetof(BrAddonReport,checksum);i++) v=(v^p[i])*16777619u;
    return v;
}

static inline bool br_addon_valid(const BrAddonReport *r,uint64_t game) {
    if (r->version!=BR_ADDON_REPORT_VERSION || r->game!=game || (game>>56)!=1 || (game&4095) ||
        r->state>BR_ADDON_MODS_OFF || r->count>BR_ADDON_MAX || r->checksum!=br_addon_checksum(r)) return false;
    if (r->state==BR_ADDON_IMAGE_ERROR || r->state==BR_ADDON_MOD_ERROR) {
        if (!br_addon_matches(game,r->failed)) return false;
    } else if (r->failed) return false;
    for (unsigned i=0;i<r->count;i++)
        if (!br_addon_matches(game,r->rows[i].id) || (i && r->rows[i-1].id>=r->rows[i].id)) return false;
    return true;
}

#define BR_ADDON_REPORT_FILE "/direct-addons.bin"
static inline bool br_addon_read(const char *data,uint64_t game,BrAddonReport *out) {
    memset(out,0,sizeof *out);
    char path[768];
    int n=snprintf(path,sizeof path,"%s" BR_ADDON_REPORT_FILE,data);
    struct stat st;
    if (n<=0 || (size_t)n>=sizeof path || lstat(path,&st) || !S_ISREG(st.st_mode) ||
        st.st_size!=(off_t)sizeof *out) return false;
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    BrAddonReport r;
    bool ok=fread(&r,1,sizeof r,f)==sizeof r && fgetc(f)==EOF && !ferror(f);
    if (fclose(f) || !ok || !br_addon_valid(&r,game)) return false;
    *out=r;
    return true;
}

// The engine calls this after resolving its actual game directory. Invalidate
// the previous snapshot even if this run has zero DLC or is interrupted.
typedef struct { BrAddonReport report; char path[160]; } BrAddonRun;
static inline void br_addon_begin(BrAddonRun *run,uint64_t title,const char *home) {
    memset(run,0,sizeof *run);
    if ((title>>56)!=1 || !home || *home!='/') return;
    run->report.game=title & ~UINT64_C(4095);
    run->report.version=BR_ADDON_REPORT_VERSION;
    int n=snprintf(run->path,sizeof run->path,"sdmc:%s" BR_ADDON_REPORT_FILE,home);
    struct stat st;
    if (n<=0 || (size_t)n>=sizeof run->path ||
        (lstat(run->path,&st) ? errno!=ENOENT : !S_ISREG(st.st_mode) || unlink(run->path)))
        run->path[0]=0;
}

static inline void br_addon_built(BrAddonRun *run,uint64_t id,uint32_t replaced,uint32_t added) {
    BrAddonReport *r=&run->report;
    if (r->count<BR_ADDON_MAX && br_addon_matches(r->game,id))
        r->rows[r->count++]=(BrAddonResult){id,replaced,added};
    r->failed=0;
    r->state=BR_ADDON_ABORTED; // Preparation can still fail after this image.
}

// Also runs on early returns. A partially prepared game must never be
// presented as a launch with successful replacements.
static inline void br_addon_finish(BrAddonRun *run) {
    if (!run->path[0]) return;
    BrAddonReport *r=&run->report;
    if (r->state!=BR_ADDON_READY) { r->count=0; memset(r->rows,0,sizeof r->rows); }
    r->checksum=br_addon_checksum(r);
    if (!br_addon_valid(r,r->game)) return;
    FILE *f=fopen(run->path,"wbx");
    if (!f) return;
    bool ok=fwrite(r,1,sizeof *r,f)==sizeof *r && !fflush(f) && !fsync(fileno(f));
    if (fclose(f) || !ok) unlink(run->path);
}

static inline void br_addon_message(const BrAddonReport *r,uint64_t game,uint64_t id,
                                    char *message,size_t room) {
    const char *result="No launch report";
    char counts[96];
    if (r->game==game && r->version==BR_ADDON_REPORT_VERSION &&
        br_addon_matches(game,id) && r->count<=BR_ADDON_MAX) {
        if (r->state==BR_ADDON_OFF) result="DLC was off";
        else if (r->state==BR_ADDON_MODS_OFF) result="Mods were off";
        else if (r->state==BR_ADDON_READY) {
            result="DLC was not loaded";
            for (unsigned i=0;i<r->count;i++) {
                const BrAddonResult *row=&r->rows[i];
                if (row->id!=id) continue;
                if (!row->replaced && !row->added) result="No mod files applied";
                else {
                    snprintf(counts,sizeof counts,"Mods applied   ·   %u replaced, %u added",
                             (unsigned)row->replaced,(unsigned)row->added);
                    result=counts;
                }
                break;
            }
        } else if (r->failed!=id) result="Launch preparation stopped";
        else result=r->state==BR_ADDON_MOD_ERROR ? "Mod read failed" : "DLC image failed";
    }
    snprintf(message,room,"Last Direct   ·   aoc/%04u   ·   %s",(unsigned)(id&4095),result);
}
