// IZ2S hands off an opaque ID. Only BreRun resolves it to a live SD entry.
typedef struct {
    IzShortcut entry;
    Cover icon;
    enum { SHORTCUT_PENDING, SHORTCUT_TARGET, SHORTCUT_SEARCH, SHORTCUT_SENT } phase;
} ShortcutStart;

static bool read_shortcut_request(const char *id, IzShortcut *out) {
    int status;
    IzShortcuts *list = load_shortcuts(&status);
    const IzShortcut *entry = status == IZ_SHORTCUT_READY ? iz_shortcut_find(list, id) : NULL;
    const bool ready = entry && entry->available && !strcmp(list->provider, IZ_NUP_VERSION);
    if (ready) *out = *entry;
    free(list);
    return ready;
}

static bool begin_shortcut(Browser *b, ShortcutStart *start, const char *id) {
    if (!id) return false;
    if (!read_shortcut_request(id, &start->entry)) {
        notice(b, "This shortcut is unavailable. Refresh the library and try again from IZ2S.");
        return false;
    }
    if (start->entry.icon[0]) {
        unsigned char *rgba = malloc(IZ_SHORTCUT_ICON_BYTES);
        if (rgba && iz_shortcut_read_icon(&start->entry, rgba))
            start->icon = (Cover){.pixels = rgba, .width = 96, .height = 96};
        else free(rgba);
    }
    return true;
}

static const Entry *shortcut_match(const Browser *b, const IzShortcut *entry) {
    IzShortcut live;
    const Entry *game = shortcut_game(b, entry, &live);
    return game && live.platform == entry->platform && !strcmp(entry->revision, live.revision) ? game : NULL;
}

static bool check_shortcut(Browser *b, Scan *scan, ShortcutStart *start) {
    LibraryScanWork *worker = scan->coordinator;
    if (start->phase == SHORTCUT_PENDING) {
        // Recovery and any automatic snapshot have finished. The cache is a
        // locator only. Never hand a cached entry directly to open_entry().
        if (iz_library_cache_read(b->cache_dir, &b->items, &b->count, &b->cache_generation)) {
            const Entry *hint = shortcut_match(b, &start->entry);
            if (hint) strcpy(worker->shortcut_path, hint->name);
            free(b->items);
            b->items = NULL;
            b->count = b->capacity = 0;
        }
        start->phase = worker->shortcut_path[0] ? SHORTCUT_TARGET : SHORTCUT_SEARCH;
        b->transfer_refresh = false;
        scan_begin(b, scan);
    }
    scan_step(b, scan);
    if (b->scanning) return false;
    worker->shortcut_path[0] = 0; // also clear the hint if thread creation failed
    const bool single = start->phase == SHORTCUT_TARGET;
    const Entry *game = (single || b->library_scan_complete) ? shortcut_match(b, &start->entry) : NULL;
    if (single && !game && !b->notice[0]) {
        // The image may have moved. Allow just one complete search.
        start->phase = SHORTCUT_SEARCH;
        scan_begin(b, scan);
        return true;
    }
    IzShortcut published;
    if (!game || !read_shortcut_request(start->entry.id, &published) ||
        strcmp(start->entry.revision, published.revision) ||
        strcmp(start->entry.title_id, published.title_id) || start->entry.platform != published.platform) {
        if (!b->notice[0]) notice(b, "Could not verify this shortcut. Check the game in the library.");
        b->shortcut_launch = false;
        return true;
    }
    start->phase = SHORTCUT_SENT;
    position_library_card(b, (size_t)(game - b->items), 0);
    (void)open_entry(b, scan, b->self);
    return true;
}

static bool shortcut_waiting(const Browser *b) {
    if (b->dialog == DIALOG_NUP_PREPARE) return b->nup_checking;
    if (b->dialog != DIALOG_LAYERED_WAIT) return false;
    switch (b->layered_work.action) {
        case LAYERED_RESTORE: case LAYERED_RETURN_SNAPSHOT: case LAYERED_RETURN_CHOICES:
#ifdef IZ_DIRECT_ENGINE
        case LAYERED_DIRECT_INSPECT: return !b->layered_work.nsp.writing;
#endif
        case LAYERED_OPEN: case LAYERED_DONORS: case LAYERED_PREVIEW: case LAYERED_LAUNCH:
            return true;
        default: return false;
    }
}

static bool advance_shortcut(Browser *b, Scan *scan, NetworkTransfer *network,
                             ShortcutStart *start, u64 keys, bool first_frame) {
    bool changed = false;
    if (b->recovery_retry) {
        b->shortcut_launch = false;
        return true;
    }
    if (shortcut_waiting(b)) {
        changed = update_dialog(b, scan, network, b->self, keys & HidNpadButton_B);
    } else if (b->dialog == DIALOG_NONE && start->phase != SHORTCUT_SENT) {
        if (keys & (HidNpadButton_B | HidNpadButton_Plus)) {
            b->exit_requested = b->settings_exit = true;
            return true;
        }
        if (!first_frame) changed = check_shortcut(b, scan, start);
    }
    if (b->exit_requested) return true;
    if (b->recovery_retry || (!shortcut_waiting(b) &&
        (b->dialog != DIALOG_NONE || start->phase == SHORTCUT_SENT))) {
        // An actionable choice, cancellation or error hands control back to
        // the ordinary dialog handler. Never replay a consumed launch.
        b->shortcut_launch = false;
        return true;
    }
    return changed;
}

static const Cover *draw_shortcut_start(const Browser *b, const ShortcutStart *start) {
    const char *stage = start->phase == SHORTCUT_SEARCH ? "Finding the game on microSD" : "Starting game";
    if (b->dialog == DIALOG_LAYERED_WAIT) stage = layered_actions[b->layered_work.action];
    if (b->dialog == DIALOG_NUP_PREPARE) stage = "Checking prepared game";
    draw_shortcut_title(&start->icon, start->entry.title, stage);
    return NULL;
}
