// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "graphics_record.h"

// The process limit applies to Direct. A LayeredFS donor has its own budget.
typedef struct {
    unsigned requested, observed, stalled_limit;
    unsigned recorded_limit;
    bool recorded, exhausted;
} BrGraphicsHistory;

static inline unsigned br_graphics_mib(uint64_t bytes) {
    return bytes && !(bytes & 1048575) && bytes <= (UINT64_C(16384)<<20) ? bytes >> 20 : 0;
}

// A presentation alone is not proof of playback. Report only recorded usage,
// the requested budget, or a VP9 failure with low headroom and no audio start.
static inline int br_graphics_sample(char *s, BrGraphicsHistory *h, char build[65]) {
    char *end;
    int audio=0;
    while ((end=strchr(s,'\n'))) {
        *end=0;
        const char *p;
        unsigned n=0,limit=0,used=0,free_kib=0;
        int consumed=0;
        if (!strncmp(s,"[game] main: ",13) && (p=strstr(s,", build "))) {
            p+=8;
            size_t len=strspn(p,"0123456789ABCDEFabcdef");
            if (len>=16 && len<=64 && p[len]==')') { memcpy(build,p,len); build[len]=0; }
        } else if (!strncmp(s,"[nx2] memory for graphics ",26) && (p=strstr(s,"the game was made for ")) &&
            sscanf(p,"the game was made for %5u MB%n",&n,&consumed)==1 && consumed && n<=16384)
            h->requested=n;
        else if (!strncmp(s,"[nvn] ",6) && (p=strstr(s,"memory for graphics: ")) &&
            sscanf(p,"memory for graphics: %5u of %5u MB in use%n",&used,&limit,&consumed)==2 &&
            consumed && used<=limit && limit<=16384 && used>h->observed) {
            h->observed=used;
            h->recorded_limit=limit;
        }
        else if (!strncmp(s,"[movie] VP9 failure ",20) &&
            sscanf(s,"[movie] VP9 failure remote limit=%8u used=%8u free=%8u KiB%n",
            &limit,&used,&free_kib,&consumed)==3 && consumed && used<=limit && limit<=16777216 &&
            limit-used==free_kib && free_kib<=4096 && !(limit%1024)) h->stalled_limit=limit/1024;
        if (!strcmp(s,"[media] state=no-start")) audio=-1;
        if (!strcmp(s,"[media] state=released") || !strcmp(s,"[media] state=started") ||
            !strcmp(s,"[media] state=read-error")) { h->stalled_limit=0; audio=1; }
        s=end+1;
    }
    return audio;
}

// Read only the header and tail on the existing card worker. Never scan games
// on the render thread or mix observations from two different program builds.
static inline BrGraphicsHistory br_graphics_log(const char *data,const char *name,char build[65]) {
    BrGraphicsHistory h={0};
    char path[768], buf[32769];
    int n=snprintf(path,sizeof path,"%s/%s",data,name);
    if (n<0 || (size_t)n>=sizeof path) return h;
    FILE *f=fopen(path,"rb");
    if (!f) return h;
    size_t read=fread(buf,1,8192,f);
    buf[read]=0;
    int audio=br_graphics_sample(buf,&h,build);
    if (read==8192 && !fseek(f,0,SEEK_END)) {
        long size=ftell(f);
        if (size>8192 && !fseek(f,size>32768 ? size-32768 : 0,SEEK_SET)) {
            buf[fread(buf,1,32768,f)]=0;
            char *first=size>32768 ? strchr(buf,'\n') : buf;
            if (first) audio=br_graphics_sample(first,&h,build);
        }
    }
    const int error=ferror(f);
    if (fclose(f) || error) return (BrGraphicsHistory){0};
    if (audio!=-1) h.stalled_limit=0;
    return h;
}

static inline BrGraphicsHistory br_graphics_history(const char *data) {
    char build[65]={0},previous[65]={0};
    BrGraphicsHistory h=br_graphics_log(data,"log.txt",build);
    if (h.stalled_limit && *build) {
        BrGraphicsHistory old=br_graphics_log(data,"log.prev.txt",previous);
        if (!strcmp(build,previous) && !old.stalled_limit && old.observed>h.observed) {
            h.observed=old.observed;
            h.recorded_limit=old.recorded_limit;
        }
    }
    return h;
}

static inline BrGraphicsHistory br_direct_graphics_history(const char *data,uint64_t title) {
    BrGraphicsRecord r;
    if (br_graphics_latest(data,title,&r)) {
        BrGraphicsHistory h={0};
        h.recorded=true;
        h.exhausted=r.failed!=0;
        h.recorded_limit=(r.limit_kib+1023)/1024;
        h.observed=(r.peak_kib+1023)/1024;
        if (r.video_stalled && !r.failed) h.stalled_limit=h.recorded_limit;
        return h;
    }
    // Older versions logged one sample per 256 presents. Keep the two
    // numbers together, even if a different host had a larger budget.
    char build[65]={0};
    return br_graphics_log(data,"log.txt",build);
}

static inline const char *br_direct_graphics_label(BrGraphicsHistory h,char label[96]) {
    if (!h.recorded_limit || h.observed>h.recorded_limit) return NULL;
    snprintf(label,96,"%s  %u / %u MiB",
             h.exhausted?"Last Direct run hit its graphics limit":
             h.stalled_limit?"Last Direct video stalled":
             h.recorded?"Last Direct graphics peak":"Last Direct graphics sample",
             h.observed,h.recorded_limit);
    return label;
}

static inline const char *br_graphics_hint(BrGraphicsHistory h,unsigned limit,char label[96]) {
    if (!limit) return NULL;
    if (h.requested>limit || h.observed>limit) {
        snprintf(label,96,"Direct %s %u MiB. Try a host with more memory.",
                 h.requested>limit ? "requests" : "used", h.requested>limit ? h.requested : h.observed);
        return label;
    }
    if (h.stalled_limit>=limit) return "Video stalled. Try a host with more graphics memory.";
    return NULL;
}
