#pragma once
#include "../layered/switch_dlc.h"
#include "../switch_archive.h"
#include "../archive_tag.h"
#include "addon_report.h"

// Used by one screen. Its worker finishes before the renderer reads the lists.
typedef struct {
    uint32_t version;
    char display[17];
} ContentVersion;
typedef struct {
    char path[512];
    uint64_t stamp, bytes, prepared_stamp, prepared_bytes, id;
    unsigned parts, index, count;
    bool patch, prepared, active, enabled;
} ContentRemoval;

enum { CONTENT_EDIT, CONTENT_REVIEW, CONTENT_CONFIRM, CONTENT_DELETE };
static struct {
    unsigned action, copy_index;
    ContentRemoval removal;
    IzUpdateList files, patches;
    uint64_t members[IZ_UPDATE_LIMIT];
    unsigned copies[IZ_UPDATE_LIMIT];
    ContentVersion versions[IZ_UPDATE_LIMIT];
    IzDlcList list;
    BrAddonReport last_direct;
    unsigned cursor;
    bool manage, direct, direct_on, direct_error, unlocked, only;
    char error[192];
} content_menu;

static unsigned content_rows(void) {
    return content_menu.patches.count + content_menu.list.count + content_menu.direct;
}

static bool content_can_change(void) {
    if (content_menu.cursor>=content_rows()) return false;
    if (content_menu.cursor<content_menu.patches.count) return true;
    return content_menu.unlocked && !(content_menu.direct_error && content_menu.cursor+1==content_rows());
}

static bool content_can_choose(void) {
    return content_menu.patches.count>1 && content_menu.cursor<content_menu.patches.count &&
        !content_menu.patches.rows[content_menu.cursor].incomplete;
}

static bool content_can_remove(void) {
    unsigned i=content_menu.cursor,n=content_menu.patches.count;
    if (i<n) return content_menu.versions[i].version && !content_menu.patches.rows[i].incomplete;
    return i-n<content_menu.list.count;
}

// A second, selectable row exposes duplicate files without changing the
// toggle index used by the worker. Never infer identity from display text.
static bool content_has_copies(unsigned i) {
    unsigned n=content_menu.patches.count;
    if (i<n) return content_menu.copies[i]>1 && content_menu.versions[i].version;
    return i-n<content_menu.list.count && content_menu.list.rows[i-n].duplicate;
}

static inline void content_move(bool down) {
    if (down) {
        if (!content_menu.manage && content_has_copies(content_menu.cursor)) content_menu.manage=true;
        else if (content_menu.cursor+1<content_rows()) {
            ++content_menu.cursor;
            content_menu.manage=false;
        }
    } else if (content_menu.manage) content_menu.manage=false;
    else if (content_menu.cursor) {
        --content_menu.cursor;
        content_menu.manage=content_has_copies(content_menu.cursor);
    }
}

static unsigned content_extra_copy(unsigned group) {
    if (group>=content_menu.patches.count) return 0;
    for (unsigned i=0;i<content_menu.files.count;++i)
        if (content_menu.members[group] & (UINT64_C(1)<<i))
            return content_menu.copies[group]>1 && content_menu.files.active==i+1 ? 1 : 0;
    return 0;
}
