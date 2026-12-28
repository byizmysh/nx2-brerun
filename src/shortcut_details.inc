// Only the UI owns the catalog. The existing card worker receives a copy of
// one game and its display fields. Navigation can interrupt recursive reads.
static void queue_selected_detail(Browser *b, const Entry *game) {
    if (!b->detail_list || !b->detail_list->count) return;
    IzShortcut key;
    describe_shortcut(game, &key);
    IzShortcut *e = iz_shortcut_find(b->detail_list, key.id);
    if (e && e->available && !strcmp(key.revision, e->revision))
        b->details_due |= UINT64_C(1) << (e - b->detail_list->entries);
}

static void write_card_export(CardWorker *work) {
    IzShortcutDetail *d = &work->detail;
    IzGameCardDetails *info = &work->result;
    if (!work->reuse_details) card_snapshot(work);
    if (!card_still_wanted(work)) return;
    if (info->active_version[0]) shortcut_text(d->version, sizeof d->version, info->active_version);
    d->direct = info->direct;
    if (!info->direct && !d->warning) d->hint[0] = 0;
    shortcut_text(d->route, sizeof d->route, info->route);
    shortcut_text(d->accounts, sizeof d->accounts, info->accounts);
    shortcut_text(d->mods, sizeof d->mods, info->mods);
    shortcut_text(d->profile, sizeof d->profile, info->profile);
    char date[32];
    shortcut_text(d->modified, sizeof d->modified, card_time_text(info->times.modified, "No saved files", date));
    shortcut_text(d->snapshot, sizeof d->snapshot, card_time_text(info->times.snapshot, "None", date));
    work->exported = iz_shortcut_detail_write(d);
    // The bulk action never waits for archive or artwork reads on the UI thread.
    if (work->export_icon.icon[0] && card_still_wanted(work)) {
        unsigned char *rgba = malloc(IZ_SHORTCUT_ICON_BYTES);
        if (rgba && !iz_shortcut_read_icon(&work->export_icon, rgba))
            memset(work->export_icon.icon, 0, sizeof work->export_icon.icon);
        free(rgba);
    }
    if (!work->export_icon.icon[0] && card_still_wanted(work) &&
        !export_shortcut_icon(work->export_cache, work->archive_reader, &work->request, &work->export_icon))
        work->exported = false;
}

static void finish_card_export(Browser *b) {
    CardWorker *work = &b->card;
    if (!b->detail_list || work->request_generation != work->generation) return;
    IzShortcut *e = iz_shortcut_find(b->detail_list, work->detail.id);
    if (!e || !e->available || strcmp(e->revision, work->detail.revision)) return;
    if (work->export_icon.icon[0] && strcmp(e->icon, work->export_icon.icon)) {
        char prior[sizeof e->icon];
        memcpy(prior,e->icon,sizeof prior);
        strcpy(e->icon, work->export_icon.icon);
        if (!iz_shortcuts_publish(b->detail_list, IZ_NUP_VERSION)) {
            memcpy(e->icon,prior,sizeof prior);
            work->exported = false;
        }
    }
    b->details_due &= ~(UINT64_C(1) << (e - b->detail_list->entries));
    if (!work->exported && b->dialog == DIALOG_OPTIONS && b->options_game.title_id == work->request.title_id)
        snprintf(b->shortcut_status, sizeof b->shortcut_status, "Shortcut saved. Refresh the library to retry card details.");
}

static void publish_next_card(Browser *b, const char *self) {
    CardWorker *work = &b->card;
    if (!b->detail_list || !b->details_due || work->active || !start_card_reader(work)) return;
    // Let the focused card and its dates settle before reading any other slot.
    if (work->wanted && (!b->card_ready || b->card_details.times.modified.state == IZ_CARD_TIME_READING)) return;
    size_t index = 0;
    const Entry *focused = b->dialog == DIALOG_OPTIONS ? &b->options_game : work->wanted ? &work->key : NULL;
    for (size_t i = 0; i < b->detail_list->count; ++i) {
        if (!(b->details_due & (UINT64_C(1) << i))) continue;
        if (!index) index = i + 1;
        if (focused && focused->title_id == strtoull(b->detail_list->entries[i].title_id, NULL, 16)) {
            index = i + 1;
            break;
        }
    }
    if (!index) return;
    --index;
    const IzShortcut *e = &b->detail_list->entries[index];
    IzShortcut live;
    const Entry *game = shortcut_game(b, e, &live);
    if (!game || !e->available || strcmp(live.revision, e->revision)) {
        b->details_due &= ~(UINT64_C(1) << index);
        return;
    }
    IzShortcutDetail *d = &work->detail;
    *d = (IzShortcutDetail){.platform=e->platform};
    strcpy(d->provider, IZ_NUP_VERSION);
    strcpy(d->id, e->id);
    strcpy(d->revision, e->revision);
    strcpy(d->title_id, e->title_id);
    shortcut_text(d->title, sizeof d->title, display_name(game));
    shortcut_text(d->format, sizeof d->format, entry_type(game));
    bytes_label(d->size, sizeof d->size, game->bytes);
    card_version(game, d->version, sizeof d->version);
    shortcut_text(d->source, sizeof d->source, game->name);
    const char *note = card_source(game);
    if (host_blocks_game(b, game) || note != game->name) {
        d->warning = 1;
        shortcut_text(d->hint, sizeof d->hint, host_blocks_game(b, game) ? "Switch 2 host required" : note);
    } else if (quick_layered_game(b, game)) {
        strcpy(d->hint, "ZL in BreRun changes mode once  /  Separate saves");
    }
    work->self = self;
#ifdef IZ_HAS_SWITCH1
    work->reset_dlc=work->dlc_dirty || !work->recent_count;
    work->dlc_dirty=false;
    strcpy(work->archive_reader, b->switch_keys);
#endif
    work->request = *game;
    work->export_icon = *e;
    strcpy(work->export_cache, b->cache_dir);
    work->request_generation = work->generation;
    work->host_usable = b->layered.support.usable;
    work->host_id = b->host_program_id;
    work->layered1 = b->original_global_settings.layered1;
    work->reuse_details = work->wanted && b->card_ready && card_key_equal(&work->key, game);
    if (work->reuse_details) work->result = b->card_details;
    else {
        const IzRecentCard *cached=recent_card(work,game);
        if (cached) {
            work->result=cached->details;
            work->reuse_details=true;
        }
    }
    work->exporting = true;
    work->exported = false;
    atomic_store_explicit(&work->done, false, memory_order_relaxed);
    atomic_store_explicit(&work->stop, false, memory_order_relaxed);
    work->active = true;
    ueventSignal(&work->wake);
}
