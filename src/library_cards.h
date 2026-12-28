// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "library_cache.h"

typedef struct {
    uint64_t id, cover;
    char alias[128], collection[48];
    uint8_t favorite, reserved[3];
    uint32_t position; // Last four reserved bytes in BRCARD01. Zero keeps automatic sorting.
} BrCard;

enum { BR_ALL, BR_FAVORITES, BR_SWITCH1, BR_SWITCH2, BR_RECENT, BR_SEARCH, BR_GROUP, BR_READY, BR_ATTENTION };
static inline bool br_dynamic_view(unsigned type) {
    return type==BR_READY || type==BR_ATTENTION;
}
static inline const char *br_status_label(unsigned type) {
    return type==BR_READY ? "Ready to play" : type==BR_ATTENTION ? "Needs attention" : "Any status";
}
typedef struct BrCards {
    char dir[512];
    uint64_t generation;
    size_t count;
    BrCard *rows;
    unsigned scope;
    bool ordered,switch1_host;
    BrRecent recent;
    struct BrCards *sections[BR_SWITCH2]; // Lazily opened by the main UI, never by the cover worker.
} BrCards;

bool br_cards_open(BrCards *cards, const char *path);
void br_cards_close(BrCards *cards);
BrCard br_card_get(const BrCards *cards, uint64_t id);
bool br_card_put(BrCards *cards, const BrCard *row);
typedef struct { uint64_t id; size_t index; } BrCardLocation;
typedef struct {
    BrCardLocation *rows;
    size_t count, cursor, visible_count;
    unsigned scope;
    uint64_t generation, section_generation;
} BrCardOrder;
bool br_card_order_begin(BrCardOrder *,const IzLibraryEntry *items,size_t count,size_t selected);
void br_card_order_move(BrCardOrder *,size_t at);
void br_card_order_end(BrCardOrder *);
bool br_card_order_save(BrCards *,const BrCardOrder *order); // NULL restores automatic order.
bool br_order_for_view(BrCards *,BrCardOrder *,unsigned scope,const IzLibraryEntry *,size_t count,size_t selected);
bool br_commit_view_order(BrCards *,const BrCardOrder *,bool reset);
bool br_card_label(const char *text, size_t limit);
void br_card_apply(const BrCards *cards, IzLibraryEntry *entry);
void br_card_strip(IzLibraryEntry *entry);
bool br_card_image(const char *dir, uint64_t key, Cover *out);
uint64_t br_card_import(const char *dir, const void *data, size_t bytes);
typedef struct { unsigned type; char query[96]; unsigned scope; } BrCardView;
static inline unsigned br_folder_scope(BrCardView view) {
    return view.type==BR_GROUP || br_dynamic_view(view.type) ? view.scope : view.type<=BR_SWITCH2 ? view.type : BR_ALL;
}
static inline const char *br_section_label(unsigned scope) {
    static const char *const labels[]={"All games","Favorites","Switch 1","Switch 2"};
    return scope<=BR_SWITCH2 ? labels[scope] : "";
}
static inline BrCards *br_loaded_folders(BrCards *cards,unsigned scope) {
    return !scope ? cards : scope<=BR_SWITCH2 ? cards->sections[scope-1] : NULL;
}
BrCards *br_folder_catalog(BrCards *cards,unsigned scope);
size_t br_card_view(BrCards *,IzLibraryEntry *,size_t,const BrCardView *);
size_t br_card_visible(const IzLibraryEntry *,size_t);
enum { BR_MAX_CARDS=8192 };
typedef struct { uint16_t present,total; } BrGroupCount;
typedef enum { BR_GROUP_SAVED, BR_GROUP_EXISTS, BR_GROUP_FAILED } BrGroupStatus;
// The sorted names borrow catalog strings until the next successful edit.
size_t br_card_groups(const BrCards *, const char **names, size_t capacity);
void br_group_counts(const BrCards *main,const BrCards *,const char **names,size_t groups,
                     const IzLibraryEntry *items,size_t count,BrGroupCount *out);
// An empty replacement clears membership only, including for unavailable titles.
BrGroupStatus br_group_edit(BrCards *,const char *name,const char *replacement);
bool br_card_code(char out[6], const char *code);
const char *br_card_lookup_title(const IzLibraryEntry *entry);
bool br_card_find(char out[6], const char *name, const char *list, size_t size);
