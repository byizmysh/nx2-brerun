// IZ2S and hbmenu hand off an opaque ID. Only BreRun resolves it to a live SD entry.
typedef struct {
    IzShortcut entry;
    bool hbmenu;
    Cover icon;
    enum { SHORTCUT_PENDING, SHORTCUT_TARGET, SHORTCUT_SEARCH, SHORTCUT_SENT } phase;
} ShortcutStart;

static bool compatible_shortcut_provider(const char *provider) {
    const char *current=IZ_NUP_VERSION;
    if (!strcmp(provider,current)) return true;
    // Only an earlier numbered build from this same release series.
    size_t base=strcspn(current,"-");
    if (!current[base] || strncmp(provider,current,base+1)) return false;
    const char *from=provider+base+1, *to=current+base+1;
    if (!*from || !*to || from[strspn(from,"0123456789")] || to[strspn(to,"0123456789")]) return false;
    return strtoull(from,NULL,10)<strtoull(to,NULL,10);
}

static bool read_shortcut_request(const char *id, IzShortcut *out) {
    int status;
    IzShortcuts *list = load_shortcuts(&status);
    const IzShortcut *entry = status == IZ_SHORTCUT_READY ? iz_shortcut_find(list, id) : NULL;
    // Catalog format v1 survives an application update. Identity, platform and
    // game revision are checked again against live metadata before launch.
    const bool ready = entry && entry->available && compatible_shortcut_provider(list->provider);
    if (ready) *out = *entry;
    free(list);
    return ready;
}

static bool begin_shortcut(Browser *b, ShortcutStart *start, const char *id) {
    if (!id) return false;
    start->hbmenu=!strncmp(id,BR_HB_REQUEST,sizeof BR_HB_REQUEST-1);
    if (start->hbmenu ? !b->original_global_settings.hb_all || !br_hb_read(id+sizeof BR_HB_REQUEST-1,&start->entry) :
                        !read_shortcut_request(id, &start->entry)) {
        notice(b, "This shortcut is unavailable. Open the library to refresh it.");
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
    return game && (live.platform == entry->platform || (game->nup && entry->platform==2)) && !strcmp(entry->revision, live.revision) ? game : NULL;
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
    if (!game || !(start->hbmenu ? br_hb_read(start->entry.id,&published) :
                                 read_shortcut_request(start->entry.id, &published)) ||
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
