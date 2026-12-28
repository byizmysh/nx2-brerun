// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <errno.h>
#include <sys/stat.h>

// The first row is reserved for games which select their own user. Never
// attribute those sessions to a cached user, donor, or the first account.
enum { BR_ACTIVITY_PROFILES=17, BR_ACTIVITY_FORMAT=0x31415242 };
typedef struct {
    uint64_t uid[2], sessions, presented_ms, observed_ms;
} BrActivityRow;
typedef struct {
    uint64_t title, serial;
    uint32_t format, count;
    BrActivityRow rows[BR_ACTIVITY_PROFILES];
    uint32_t checksum;
} BrActivity;

static inline uint32_t br_activity_sum(const BrActivity *a) {
    uint32_t h=2166136261u;
    for (size_t i=0;i<offsetof(BrActivity,checksum);i++)
        h=(h^((const unsigned char *)a)[i])*16777619u;
    return h;
}
static inline bool br_activity_valid(const BrActivity *a,uint64_t title,unsigned slot) {
    if (!title || a->title!=title || !a->serial || (a->serial&1)!=slot ||
        a->format!=BR_ACTIVITY_FORMAT || !a->count || a->count>BR_ACTIVITY_PROFILES ||
        a->checksum!=br_activity_sum(a)) return false;
    for (unsigned i=0;i<a->count;i++) {
        const BrActivityRow *r=a->rows+i;
        if (r->presented_ms>r->observed_ms || (!r->sessions && (i || r->observed_ms)) ||
            (!!(r->uid[0] || r->uid[1]) != !!i)) return false;
        for (unsigned j=0;j<i;j++) if (!memcmp(a->rows[j].uid,r->uid,sizeof r->uid)) return false;
    }
    return true;
}
static inline bool br_activity_path(char path[832],const char *root,unsigned slot) {
    if (!root || !*root || slot>1) return false;
    int n=snprintf(path,832,"%s/activity-v1.%u",root,slot);
    return n>0 && n<832;
}
static inline bool br_activity_read(const char *root,uint64_t title,BrActivity *out) {
    memset(out,0,sizeof *out);
    bool clean=true;
    for (unsigned i=0;i<2;i++) {
        char path[832];
        struct stat st;
        if (!br_activity_path(path,root,i)) return false;
        if (lstat(path,&st)) { if (errno!=ENOENT) clean=false; continue; }
        if (!S_ISREG(st.st_mode) || st.st_size!=(off_t)sizeof *out) { clean=false; continue; }
        FILE *f=fopen(path,"rb");
        if (!f) { clean=false; continue; }
        BrActivity candidate;
        bool ok=fread(&candidate,1,sizeof candidate,f)==sizeof candidate && fgetc(f)==EOF && !ferror(f);
        if (fclose(f) || !ok || !br_activity_valid(&candidate,title,i)) { clean=false; continue; }
        if (candidate.serial>out->serial) *out=candidate;
    }
    return clean && title;
}
// Capture a base once at handoff. All later checkpoints replace this session's
// contribution, even if an earlier write failed or the terminal event repeats.
typedef struct {
    BrActivity base;
    uint64_t serial, last_ms, observed_ms;
    unsigned row;
    bool ready;
} BrActivitySession;
static inline void br_activity_begin(BrActivitySession *s,const char *root,uint64_t title,
                                     const uint64_t uid[2],uint64_t start) {
    memset(s,0,sizeof *s);
    BrActivity *a=&s->base;
    if (!br_activity_read(root,title,a) && !a->serial) return;
    if (!a->serial) { a->format=BR_ACTIVITY_FORMAT; a->title=title; a->count=1; }
    for (;s->row<a->count;s->row++) if (!memcmp(uid,a->rows[s->row].uid,sizeof a->rows[0].uid)) break;
    if (s->row==BR_ACTIVITY_PROFILES) return;
    if (s->row==a->count) {
        BrActivityRow *row=&a->rows[a->count++];
        *row=(BrActivityRow){.uid={uid[0],uid[1]}};
    }
    s->serial=a->serial;
    s->last_ms=start;
    s->ready=true;
}
static inline void br_activity_poll(BrActivitySession *s,uint64_t ms) {
    if (!s->ready || ms<s->last_ms) return;
    uint64_t delta=ms-s->last_ms;
    s->last_ms=ms;
    // The writer normally samples every two seconds. Never bridge sleep or
    // a missing writer with wall time from the launcher's next startup.
    if (delta<=4500) s->observed_ms+=delta;
}
static inline bool br_activity_save(BrActivitySession *s,const char *root,uint64_t presented) {
    if (!s->ready || s->serial==UINT64_MAX) return false;
    BrActivity next=s->base;
    BrActivityRow *row=&next.rows[s->row];
    uint64_t observed=s->observed_ms>presented ? s->observed_ms : presented;
    if (!observed || row->sessions==UINT64_MAX || UINT64_MAX-row->presented_ms<presented ||
        UINT64_MAX-row->observed_ms<observed) return false;
    row->sessions++;
    row->presented_ms+=presented;
    row->observed_ms+=observed;
    next.serial=s->serial+1;
    next.checksum=br_activity_sum(&next);
    char file[832];
    struct stat st;
    if (!br_activity_path(file,root,next.serial&1) ||
        (lstat(file,&st) ? errno!=ENOENT : !S_ISREG(st.st_mode))) return false;
    FILE *f=fopen(file,"wb");
    if (!f) return false;
    bool ok=fwrite(&next,1,sizeof next,f)==sizeof next && !fflush(f);
    if (fclose(f) || !ok) return false;
    s->serial=next.serial;
    return true;
}

typedef struct {
    BrActivity book;
    BrActivityRow total;
    char names[BR_ACTIVITY_PROFILES][33];
    unsigned row;
    bool partial;
} BrActivityPage;
static inline bool br_activity_total(BrActivityPage *p) {
    p->total=(BrActivityRow){0};
    for (unsigned i=0;i<p->book.count;++i) {
        const BrActivityRow *r=&p->book.rows[i];
        if (UINT64_MAX-p->total.sessions<r->sessions ||
            UINT64_MAX-p->total.observed_ms<r->observed_ms) return false;
        p->total.sessions+=r->sessions;
        p->total.presented_ms+=r->presented_ms;
        p->total.observed_ms+=r->observed_ms;
    }
    return true;
}
