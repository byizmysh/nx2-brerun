// SPDX-License-Identifier: GPL-2.0-only
// Both shortcuts use normal preparation, donor checks and user selection.
// The temporary entry does not change the default launch method.
static void try_layered_once(Browser *b, const char *self, const Entry *game) {
    if (!quick_layered_game(b, game)) return;
    open_game_options(b, game, false);
    b->dialog = b->profile_launch_return = DIALOG_NONE;
    b->layered_options.active = b->direct_launch_retry = b->direct_error_log = false;
    b->direct_retry_has_profile = false;
    b->launch_focus.path[0] = 0;
    if (game->nup) open_nup_prepare(b, NUP_INTENT_PLAY);
    else {
        char path[512];
        Entry once = *game;
        once.layered_only = true;
        if (join_path(path, view_path(b), once.name)) open_layered(b, self, path, &once, false);
        else notice(b, "The game path is too long.");
    }
}

static void retry_layered(Browser *b, const char *self) {
    // A Direct error can arrive in a new process before the library has loaded.
    // Re-open the failed path and verify its title instead of using the cursor.
    if (!can_retry_layered(b)) return;
    const IzLaunchError *error = &b->launch_error;
    const char *path = error->path;
    struct stat st;
    Entry game = {0};
    if (strlen(path + 6) >= sizeof game.name || lstat(path, &st)) goto changed;
    strcpy(game.name, path + 6);
    if (S_ISDIR(st.st_mode)) {
        if (!iz_probe_loose(path, &game.bytes, &game.title_id)) goto changed;
        game.loose = true;
    } else if (S_ISREG(st.st_mode)) {
        NupPreview preview = {0};
        unsigned parts = 0;
        if (!iz_probe_nup_parts(path, &preview, &parts) || preview.incomplete) goto changed;
        game.nup = true;
        game.switch2_edition = preview.switch2_edition;
        game.title_id = preview.title_id;
        game.bytes = preview.size;
        game.parts = parts;
        game.split = preview.split;
        game.nup_addons = preview.addons;
        memcpy(game.title, preview.title, sizeof game.title);
        memcpy(game.nup_index, preview.index_digest, sizeof game.nup_index);
    } else goto changed;
    if (game.title_id != error->title) goto changed;
    try_layered_once(b, self, &game);
    return;
changed:
    b->direct_launch_retry = false;
    b->launch_error.reason = "The game changed or could not be read. Refresh the library and check the files.";
    b->launch_error.stage = "Reopen game";
}
