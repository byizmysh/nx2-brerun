#pragma once
#include "archive_inventory.h"
#include <strings.h>
#include "duplicate_compare.h"

// The index is only an invitation to review. Each source and its prepared
// counterpart are reopened and verified again on the deletion worker.
typedef struct {
    IzLibraryEntry game;
    bool marked;
    char keep[512]; // Empty for the established prepared NUP check.
} Duplicate;
static inline bool br_base_source(const IzLibraryEntry *e) {
    if (!e->bytes || !e->title_id || (e->title_id&0xfff) || e->collection || e->directory || e->loose ||
        e->incomplete || e->split || e->parts>1 || !iz_library_game_path(e->name) ||
        iz_library_update_file(e->name) || iz_library_addon_file(e->name)) return false;
    const char *suffix=strrchr(e->name,'.');
    if (!suffix) return false;
    if (e->nup) return (e->title_id>>56)==4 && e->nup_addons==NUP_ADDONS_NONE &&
        e->nup_index[0] && !strcasecmp(suffix,".nup");
    return (e->title_id>>56)==1 && e->switch1 &&
        (!strcasecmp(suffix,".nsp") || !strcasecmp(suffix,".xci") || !strcasecmp(suffix,".nsz"));
}
static inline const char *br_review_keep(const IzLibraryEntry *e,const IzLibraryEntry *items,size_t count) {
    if (!br_base_source(e)) return NULL;
    const char *keep=NULL;
    for (size_t i=0;i<count;i++) {
        const IzLibraryEntry *v=items+i;
        if (!strcasecmp(e->name,v->name)) return NULL;
        if (!keep && v->title_id==e->title_id && v->bytes==e->bytes && v->package_version==e->package_version &&
            br_base_source(v) && !strcasecmp(strrchr(e->name,'.'),strrchr(v->name,'.')) &&
            (!e->nup || (!v->layered_prepared && !strcmp(v->nup_index,e->nup_index)))) keep=v->name;
    }
    return keep;
}
static inline bool br_review_candidate(const IzLibraryEntry *e) {
    return e->nup && !e->incomplete && e->layered_prepared && !e->collection &&
        e->title_id && e->bytes && e->nup_index[0] && e->nup_addons==NUP_ADDONS_NONE;
}
static inline size_t br_review_list(Duplicate *out, size_t cap, const IzLibraryEntry *items, size_t count,
                                    const IzArchiveExcluded *other, size_t hidden) {
    size_t n=0;
    if (!out || (!items && count) || (!other && hidden) || hidden>SIZE_MAX-count) return 0;
    for (size_t i=0;i<count+hidden && n<cap;++i) {
        if (i>=count && other[i-count].reason!=IZ_ARCHIVE_EXCLUDED_DUPLICATE) continue;
        const IzLibraryEntry *e=i<count ? items+i : &other[i-count].entry;
        const char *keep=NULL;
        if (!br_review_candidate(e) && (i<count || !(keep=br_review_keep(e,items,count)))) continue;
        size_t j=0;
        while (j<n && strcasecmp(out[j].game.name,e->name)) ++j;
        if (j==n) {
            out[n]=(Duplicate){.game=*e};
            if (keep) strcpy(out[n].keep,keep);
            ++n;
        }
    }
    return n;
}
static inline uint64_t br_review_bytes(const Duplicate *items, size_t count, bool marked) {
    uint64_t sum=0;
    for (size_t i=0;i<count;++i) {
        if (marked && !items[i].marked) continue;
        if (items[i].game.bytes>UINT64_MAX-sum) return UINT64_MAX;
        sum+=items[i].game.bytes;
    }
    return sum;
}
