// SPDX-License-Identifier: GPL-2.0-only
// Build a fresh deletion plan on the worker, both before and after consent.
// No path from update.cfg, no recursive directory deletion and no wildcards.
#include "archive_remove.h"

static bool package_review(ContentRemoval *plan,const char *base,bool apply) {
    if (!plan->path[0]) return plan->prepared;
    size_t base_len,n;
    const IzArchiveKind kind=iz_archive_kind(plan->path,&n);
    if ((kind!=IZ_ARCHIVE_NSP && kind!=IZ_ARCHIVE_NSZ) || !iz_archive_first(plan->path) ||
        !iz_archive_kind(base,&base_len) || (n==base_len && !strncasecmp(plan->path,base,n)) ||
        !package_path_safe(plan->path)) return false;
    IzSwitchArchive *archive=iz_archive_create(plan->path);
    if (!archive) return false;
    const uint64_t size=iz_archive_size(archive);
    bool ok=iz_archive_check_pfs0(nup_parts_read,&archive->parts,size);
    iz_archive_close(archive);
    if (!apply) {
        plan->bytes=size;
        plan->stamp=archive->stamp;
        plan->parts=iz_archive_part_count(archive);
    } else {
        ok=ok && size==plan->bytes && plan->stamp==archive->stamp &&
            plan->parts==iz_archive_part_count(archive);
        if (ok) ok=remove_reviewed_parts(archive);
    }
    iz_archive_destroy(archive);
    return ok;
}

static bool review_patch(Browser *b,ContentRemoval *plan,unsigned cursor) {
    IzUpdateList *now=malloc(sizeof *now);
    if (!now) return false;
    const IzUpdateList *old=&content_menu.files;
    bool ok=iz_archive_updates_for(b->switch_update_source,old->member,now) && now->count==old->count &&
        now->active==old->active;
    for (unsigned i=0;ok && i<old->count;++i) {
        ok=!strcmp(old->rows[i].path,now->rows[i].path) && old->rows[i].enabled==now->rows[i].enabled;
        if (!(content_menu.members[cursor] & (UINT64_C(1)<<i))) continue;
        if (plan->count++==plan->index) {
            strcpy(plan->path,old->rows[i].path);
            plan->active=i+1==old->active;
        }
    }
    free(now);
    IzSwitchArchivePreview info;
    plan->patch=true;
    plan->id=content_menu.versions[cursor].version;
    return ok && plan->path[0] && package_path_safe(plan->path) &&
        iz_switch1_member_preview(b->switch_update_source,b->switch_keys,old->member,false,true,plan->path,&info) &&
        !info.embedded_update && info.title && info.title==content_menu.list.game &&
        info.update_version==plan->id;
}

static bool review_addon(Browser *b,const char *data,ContentRemoval *plan,unsigned cursor) {
    const IzDlcList *list=&content_menu.list;
    const IzDlcRow *row=list->rows+cursor;
    IzDlcList *now=calloc(1,sizeof *now);
    IzDlcSources *sources=calloc(1,sizeof *sources);
    if (!now || !sources) { free(now); free(sources); return false; }
    now->game=list->game;
    sources->id=plan->id=row->id;
    bool ok=iz_dlc_sources(now,b->switch_update_source,data,sources) && cursor<now->count &&
        now->rows[cursor].id==row->id && now->rows[cursor].enabled==row->enabled &&
        now->rows[cursor].prepared==row->prepared && now->rows[cursor].duplicate==row->duplicate &&
        !strcmp(now->rows[cursor].source,row->source);
    plan->count=sources->count ? sources->count : 1;
    plan->enabled=row->enabled;
    if (sources->count>plan->index) strcpy(plan->path,sources->files[plan->index]);
    plan->prepared=row->prepared && sources->count<=1;
    free(sources);
    free(now);
    return ok && plan->index<plan->count && (!plan->prepared ||
        iz_dlc_review_prepared(data,list->game,row,&plan->prepared_stamp,&plan->prepared_bytes));
}

static bool remove_content(Browser *b,const char *self) {
    ContentRemoval next={.index=content_menu.copy_index};
    const ContentRemoval *old=&content_menu.removal;
    const bool apply=content_menu.action==CONTENT_DELETE;
    const unsigned i=content_menu.cursor,n=content_menu.patches.count;
    char data[704];
    content_menu.action=CONTENT_EDIT;
    if (lfs_in_place()) {
        strcpy(content_menu.error,"Restore the previous LayeredFS session first.");
        return false;
    }
    bool ok=content_can_remove() && package_path_safe(b->switch_update_source);
    if (ok && i<n) ok=review_patch(b,&next,i);
    else if (ok) ok=iz_game_data_path(self,content_menu.list.game,data,sizeof data) &&
        (!content_menu.list.rows[i-n].prepared || package_path_safe(data)) && review_addon(b,data,&next,i-n);
    if (!ok || !package_review(&next,b->switch_update_source,false)) {
        strcpy(content_menu.error,"Could not verify the selected files. Refresh and retry.");
        return false;
    }
    if (!apply) {
        content_menu.removal=next;
        content_menu.action=CONTENT_CONFIRM;
        return false;
    }
    if (old->id!=next.id || old->index!=next.index || old->count!=next.count ||
        old->patch!=next.patch || old->prepared!=next.prepared || old->active!=next.active ||
        old->enabled!=next.enabled || old->stamp!=next.stamp || old->bytes!=next.bytes ||
        old->parts!=next.parts || old->prepared_bytes!=next.prepared_bytes ||
        old->prepared_stamp!=next.prepared_stamp || strcmp(old->path,next.path) || lfs_in_place()) {
        strcpy(content_menu.error,"Selection changed. Nothing deleted. Refresh and retry.");
        return false;
    }
    // Remove a verified cache first. If removing the package fails, the
    // original is still present and the cache can be prepared again.
    if (next.prepared)
        ok=iz_dlc_remove_prepared(data,content_menu.list.game,content_menu.list.rows+(i-n),next.prepared_stamp);
    if (ok) ok=package_review(&next,b->switch_update_source,true);
    refresh_content(b,self);
    if (!ok) strcpy(content_menu.error,"Deletion incomplete. Check the SD card and remaining files.");
    return true; // An interrupted deletion may have changed the library too.
}
