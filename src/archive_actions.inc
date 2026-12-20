// SPDX-License-Identifier: GPL-2.0-only
static bool archive_action(Browser *b,const char *self,u64 keys) {
    if (b->content_catalog || b->archive_cursor>=b->archive_count || !b->archive_indices) return false;
    const IzArchiveExcluded *excluded;
    const Entry *game=archive_entry(b,b->archive_cursor,&excluded);
    unsigned actions=br_archive_actions(game,excluded!=NULL,b->scanning || b->recovery_retry);
    if (!actions || b->layered_work.active || lfs_in_place() || lfs_language_pending() || iz_return_pending()) return false;
    if (keys==HidNpadButton_ZR && (actions&BR_PARTS) && game_option_available(game,GAME_OPTION_ARCHIVE)) {
        Entry original=b->options_game;
        b->options_game=*game;
        b->options_from_layered=false;
        b->archive_return=true;
        open_sd_parts(b);
        b->options_game=original;
        return true;
    }
    if (keys==HidNpadButton_Y && (actions&BR_PREPARE) && game->nup) {
        Entry original=b->options_game;
        b->options_game=*game;
        b->options_from_layered=false;
        open_nup_prepare(b,NUP_INTENT_MANAGE);
        b->options_game=original;
        return true;
    }
    char path[512];
    if (!join_path(path,view_path(b),game->name)) return false;
    if (keys==HidNpadButton_Y && (actions&BR_PREPARE)) {
        open_layered(b,self,path,game,true);
        return true;
    }
#ifdef IZ_DIRECT_ENGINE
    if (keys==HidNpadButton_ZL && (actions&BR_CONVERT)) {
        LayeredWork *work=&b->layered_work;
        memset(&work->nsp,0,sizeof work->nsp);
        work->entry=*game;
        work->direct_import_requested=false;
        strcpy(work->path,path);
        start_layered_work(b,self,LAYERED_DIRECT_INSPECT);
        return true;
    }
#endif
    return false;
}
