// SPDX-License-Identifier: GPL-2.0-only
#ifndef BR_FOLDER_ART_H
#define BR_FOLDER_ART_H

#include <string.h>
#include "library_cards.h"
#include "library_shelf.h"

static inline bool br_focus_size(int w,int h) {
    return w>=320 && w<=2048 && h>=120 && h<=1080 && 2*w>=3*h && w<=4*h;
}

bool br_image_wide(const void *, size_t);

typedef struct {
    char name[sizeof ((BrCard *)0)->collection];
    Cover image;
    bool checked;
} BrFolderTile;

typedef struct {
    uint64_t generation;
    unsigned scope;
    bool visible;
    BrFolderTile tiles[BR_SHELF_SIZE];
} BrFolderPage;

static inline bool br_folder_stem(char stem[48], const char *name) {
    if (!name || !*name || !br_card_label(name,48)) return false;
    size_t i=0;
    for (;name[i];++i) stem[i]=strchr("/\\:*?\"<>|",name[i]) ? '_' : name[i];
    stem[i]=0;
    while (i && (stem[i-1]=='.' || stem[i-1]==' ')) stem[--i]='_';
    return true;
}

static inline const char *br_folder_subdir(unsigned scope) {
    static const char *const paths[]={"","favorites/","switch1/","switch2/"};
    return scope<=BR_SWITCH2 ? paths[scope] : NULL;
}
bool br_focus_read(const char *dir,uint64_t id,Cover *out);
bool br_folder_read(const char *dir,unsigned scope,const char *name,Cover *out);
// NULL names closes the page. Unused positions are NULL.
void br_folder_bind(BrFolderPage *page,unsigned scope,const char *const *names);
bool br_folder_accept(BrFolderPage *page, uint64_t generation, unsigned pos, Cover *result);

#endif
