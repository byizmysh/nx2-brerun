#ifdef IZ_DIRECT_ENGINE
static bool play_primary_direct1(Browser *b, const char *self, const Entry *game) {
    if (!(game->switch1 || game->loose) || !switch1_can_direct(game)) return false;
    b->options_game = *game;
    b->options_from_layered = b->layered_options.active = b->archive_return = false;
    b->direct_retry_has_profile = b->direct_launch_retry = b->direct_error_log = false;
    b->profile_launch_return = DIALOG_NONE;
    b->launch_focus.path[0] = 0;
    start_direct1(b,self);
    return true;
}
#endif
static void play_alternative(Browser *b, Scan *scan, const char *self) {
    if (b->selected >= b->count) return;
    const Entry *game = &b->items[b->selected];
    const LibraryAlternative alt = library_alternative(b, game);
    if (alt == PLAY_ONLY) return;
    if (alt == PLAY_READING) {
        notice(b, "Reading the launch method. Wait for the ZL button.");
        return;
    }
    if (b->scanning) invalidate_library_scan(scan->coordinator);
#ifdef IZ_DIRECT_ENGINE
    if (alt==PLAY_DIRECT1) {
        play_primary_direct1(b,self,game);
        return;
    }
#endif
    if (alt == PLAY_LAYERED2) {
        try_layered_once(b, self, game);
        return;
    }
    b->options_game = *game;
    b->options_from_layered = b->layered_options.active = b->archive_return = false;
    b->direct_retry_has_profile = b->direct_launch_retry = b->direct_error_log = false;
    b->profile_launch_return = DIALOG_NONE;
    b->launch_focus.path[0] = 0;
    char path[512];
    if (!join_path(path, view_path(b), game->name)) notice(b, "The game path is too long.");
    else if (alt == PLAY_LAYERED1) open_layered(b,self,path,game,false);
    else queue_direct(b, self, path, game->title_id, NULL);
}
