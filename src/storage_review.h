// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "storage.h"
#include "archive_inventory.h"
#include <string.h>
#include <strings.h>

// A filename revision is only a hint for differently sized NSP/NSZ copies.
static inline uint32_t br_source_revision(const char *path) {
    const char *leaf=strrchr(path,'/');
    const char *s=leaf ? leaf+1 : path;
    for (;(s=strchr(s,'['));++s) {
        if ((s[1]!='v' && s[1]!='V') || s[2]<'0' || s[2]>'9') continue;
        uint32_t v=0;
        const char *d=s+2;
        for (;*d>='0' && *d<='9';d++) {
            unsigned n=*d-'0';
            if (v>(UINT32_MAX-n)/10) return 0;
            v=10*v+n;
        }
        if (*d==']') return v;
    }
    return 0;
}

// Snapshot the current index before starting the worker. Do not retain pointers
// into a rescan or guess a title from the human-readable part of its filename.
static inline void br_storage_sources(BrFileReview *list,uint64_t title,
    const IzLibraryEntry *entries,size_t count,const IzArchiveExcluded *excluded,size_t hidden) {
    memset(list,0,sizeof *list);
    uint64_t base=title&~UINT64_C(4095);
    if (!base || (count && !entries) || (hidden && !excluded) || count>SIZE_MAX-hidden) {
        list->incomplete=true; return;
    }
    for (size_t i=0;i<count+hidden;i++) {
        const IzLibraryEntry *e=i<count ? entries+i : &excluded[i-count].entry;
        if (!(e->nup || e->switch1 || e->archive) || e->directory || e->loose ||
            !e->title_id || !iz_library_game_path(e->name)) continue;
        unsigned kind=iz_library_addon_file(e->name)?BR_SOURCE_DLC:
                      iz_library_update_file(e->name)?BR_SOURCE_UPDATE:BR_SOURCE_IMAGE;
        if ((e->title_id&~UINT64_C(4095))!=base+(kind==BR_SOURCE_DLC ? 4096 : 0)) continue;
        if (kind==BR_SOURCE_IMAGE && e->title_id!=title) continue;
        unsigned j=0;
        while (j<list->count && strcasecmp(list->rows[j].path,e->name)) ++j;
        if (j<list->count) continue;
        if (list->count>=BR_FILE_LIMIT-16) { list->incomplete=true; break; }
        BrStorageItem *r=&list->rows[list->count++];
        strcpy(r->path,e->name);
        r->bytes=e->bytes; r->kind=kind; r->version=e->package_version ? e->package_version : br_source_revision(e->name);
        r->incomplete=e->incomplete || !e->bytes || (e->split && !e->parts);
        r->shared=e->collection;
        r->split=e->split || e->parts>1;
        for (unsigned k=0;k<j;k++) {
            BrStorageItem *other=&list->rows[k];
            const char *left=strrchr(other->path,'/'),*right=strrchr(r->path,'/');
            if (!strcasecmp(left?left+1:other->path,right?right+1:r->path))
                other->same_name=r->same_name=true;
        }
        // Matching sizes alone never prove equality. A shared image is never
        // offered as a duplicate. Deletion still needs independent verification.
        if (r->incomplete || r->shared || kind==BR_SOURCE_DLC) continue;
        for (unsigned k=0;k<j;k++) {
            BrStorageItem *other=&list->rows[k];
            if (!other->incomplete && !other->shared && other->kind==kind &&
                ((r->version && other->version==r->version) ||
                 (!r->version && !other->version && r->bytes==other->bytes)))
                r->possible_copy=other->possible_copy=true;
        }
    }
    list->archive_count=list->count;
}
