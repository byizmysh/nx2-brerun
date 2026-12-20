// SPDX-License-Identifier: GPL-2.0-only
// Source archives never enter donor selection, launch, or save preparation.
// A completed measurement or import returns here for the next space review.
static void archive_prepare_next(Browser *b,const char *self) {
    IzLayeredSession *l=&b->layered;
    if (l->settings_unreadable || l->screen==IZ_LFS_MESSAGE) return;
    if (b->recovery_retry || lfs_in_place() || iz_return_pending() || lfs_language_pending()) {
        layered_note(l,"Complete donor recovery first.");
        return;
    }
    if (!l->nsz || !l->id || l->id!=b->layered_entry.title_id) {
        layered_note(l,"Game identity changed. Refresh Source archives.");
        return;
    }
    if (l->folder[0]) {
        layered_note(l,"The prepared copy is ready. Your source and saves are unchanged.");
        return;
    }
    if (!l->nsz_cache[0] && !l->import_bytes) {
        iz_layered_measure_import(l,self);
        if (l->screen==IZ_LFS_EXTRACTING) appletSetAutoSleepDisabled(true);
        return;
    }
    l->copy_bytes=l->import_bytes;
    if (l->nsz_cache[0] && !iz_layered_switch_size(l->nsz_cache,l->unpack_bytes,&l->copy_bytes)) {
        layered_note(l,"Check ExeFS and RomFS on microSD. Parts may be missing, unreadable or mixed with another copy.");
        return;
    }
    l->replace_previous=l->replace_confirmed=false;
    l->keep_previous=true;
    review_preparation_space(b,self,IZ_LFS_EXTRACT);
}
