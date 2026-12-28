/* Each scan reads an immutable snapshot. The controller thread alone changes
 * the displayed list and approves a completed generation for persistence. */
struct LibraryScanWork {
    Thread thread;
    UEvent wake, decision;
    atomic_bool stopping, canceled, awaiting, approved, finished;
    atomic_size_t found;
    bool started, busy, retiring, show_all, switch_saves_active, read_reports;
    View view;
    char path[512], keys[512], save_root[512];
    char shortcut_path[512];   // One lookup only. Never publish this as the SD index.
    // Unsorted immutable prefixes allow entering a folder before the final
    // sort. The producer owns/cleans the displaced array after each handoff.
    Entry *preview;
    size_t preview_count, next_preview;
    atomic_bool preview_ready;
    size_t copied;
    Entry *baseline;
    size_t count;
    Browser *result;
    const char *self;
    char cache[512];
    uint64_t cache_generation;
    bool filtered;
};

static void publish_file_rows(LibraryScanWork *w, const Browser *files) {
    const size_t n = files->count;
    if (!n || n < w->next_preview || atomic_load_explicit(&w->preview_ready, memory_order_acquire)) return;
    // Doubling bounds total prefix copying to O(n) over a directory scan.
    w->next_preview = n > SIZE_MAX / 2 ? SIZE_MAX : 2 * n;
    Entry *copy = realloc(w->preview, n * sizeof *copy);
    if (!copy) return;  // the original listing can still complete
    w->preview = copy;
    memcpy(copy, files->items, n * sizeof *copy);
    w->preview_count = n;
    atomic_store_explicit(&w->preview_ready, true, memory_order_release);
}

static bool take_file_rows(Browser *b, LibraryScanWork *w) {
    if (!atomic_load_explicit(&w->preview_ready, memory_order_acquire)) return false;
    Entry *old = b->items;
    b->items = w->preview;
    b->count = b->capacity = w->preview_count;
    w->preview = old;
    atomic_store_explicit(&w->preview_ready, false, memory_order_release);
    return true;
}

static bool scan_was_canceled(LibraryScanWork *w) {
    return w && atomic_load_explicit(&w->canceled, memory_order_acquire);
}

static void invalidate_library_scan(LibraryScanWork *w) {
    if (!w) return;
    if (w->busy) {
        atomic_store_explicit(&w->canceled, true, memory_order_release);
        ueventSignal(&w->decision);
    }
    w->copied = 0;
}

static bool approve_scan_publication(LibraryScanWork *w) {
    atomic_store_explicit(&w->awaiting, true, memory_order_release);
    while (!atomic_load_explicit(&w->canceled, memory_order_acquire)) {
        if (atomic_load_explicit(&w->approved, memory_order_acquire)) return true;
        waitSingle(waiterForUEvent(&w->decision), UINT64_MAX);
    }
    return false;
}

static void free_scan_result(LibraryScanWork *w) {
    free(w->preview);
    w->preview = NULL;
    if (w->result) {
        free(w->result->items);
        free(w->result->archive_excluded);
        free(w->result);
        w->result = NULL;
    }
    free(w->baseline);
    w->baseline = NULL;
}

// A cached entry supplies only a location. Rebuild the live entry with the
// normal classifier without following any queued subfolders or cached NUPs.
static void read_shortcut_target(Browser *catalog, Scan *scan, const char *relative) {
    char path[512];
    if (!iz_library_game_path(relative) || !join_path(path, sd_root, relative)) return;
    scan->sd = fsdevGetDeviceFileSystem("sdmc");
    if (!scan->sd) return;
    struct stat st;
    for (char *p = path + sizeof sd_root - 1; (p = strchr(p, '/')); ++p) {
        *p = 0;
        if (lstat(path, &st) || !S_ISDIR(st.st_mode)) return;
        *p = '/';
    }
    if (lstat(path, &st) || (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))) return;
    const char *leaf = strrchr(path, '/') + 1;
    FsDirectoryEntry *row = &scan->rows[0];
    if (strlen(leaf) >= sizeof row->name) return;
    strcpy(row->name, leaf);
    row->type = S_ISDIR(st.st_mode) ? FsDirEntryType_Dir : FsDirEntryType_File;
    row->file_size = st.st_size;
    memcpy(scan->path, path, leaf - path);
    if (leaf > path + sizeof sd_root - 1) scan->path[leaf - path - 1] = 0;
    scan_entry(catalog, scan, row);
    if (row->type == FsDirEntryType_Dir && scan->todo && !catalog->scan_count) {
        // Loose RomFS is normally discovered via its first file.
        strcpy(scan->path, path);
        char image[512];
        const char *part = "romfs.bin";
        if (!join_path(image, path, part)) return;
        if (lstat(image, &st)) {
            part = "romfs.bin.00";
            if (errno != ENOENT || !join_path(image, path, part) || lstat(image, &st)) return;
        }
        if (!S_ISREG(st.st_mode)) return;
        strcpy(row->name, part);
        row->type = FsDirEntryType_File;
        row->file_size = st.st_size;
        scan_entry(catalog, scan, row);
    }
    if (catalog->scan_count != 1 || scan->incomplete || scan->no_memory || scan->rejects ||
        strcmp(scan->games[0].name, relative) || iz_library_filter_switch1(scan->games, 1) != 1) return;
    catalog->items = scan->games;
    catalog->count = catalog->capacity = 1;
    scan->games = NULL;
}

static void read_library_scan(void *context) {
    LibraryScanWork *w = context;
    for (;;) {
        waitSingle(waiterForUEvent(&w->wake), UINT64_MAX);
        if (atomic_load_explicit(&w->stopping, memory_order_acquire)) return;
        if (w->retiring) {
            free_scan_result(w);
            atomic_store_explicit(&w->finished, true, memory_order_release);
            continue;
        }
        Browser *catalog = calloc(1, sizeof *catalog);
        if (catalog) {
            catalog->self = w->self;
            catalog->view = w->view;
            if (w->view == VIEW_FILES) {
                strcpy(catalog->path, w->path);
                strcpy(catalog->switch_keys, w->keys);
                catalog->show_all = w->show_all;
            } else if (w->view == VIEW_SAVES) {
                strcpy(catalog->save_path, w->path);
                strcpy(catalog->save_root, w->save_root);
                catalog->switch_saves_active = w->switch_saves_active;
            }
#ifdef BR_CARD_UI
            if (w->count>1) qsort(w->baseline,w->count,sizeof *w->baseline,entry_order);
#endif
            catalog->items = w->baseline;
            catalog->count = catalog->capacity = w->count;
            catalog->cache_generation = w->cache_generation;
            catalog->library_cache_filtered = w->filtered;
            strcpy(catalog->cache_dir, w->cache);
            w->baseline = NULL;
            Scan scan = {.job = w};
            if (w->view == VIEW_LIBRARY) iz_find_import_keys(catalog->self, catalog->switch_keys, sizeof catalog->switch_keys);
            if (w->view == VIEW_LIBRARY && w->shortcut_path[0])
                read_shortcut_target(catalog, &scan, w->shortcut_path);
            else scan_open_roots(catalog, &scan);
            while (catalog->scanning && !atomic_load_explicit(&w->canceled, memory_order_acquire)) {
                scan_step_io(catalog, &scan);
                atomic_store_explicit(&w->found, w->view == VIEW_LIBRARY ? catalog->scan_count : catalog->count, memory_order_relaxed);
            }
            scan_stop(&scan);
#ifdef BR_PLAY_HISTORY
            if (w->read_reports && !atomic_load(&w->canceled)) br_play_read(&br_scanned_reports,w->self);
#endif
        }
        w->result = catalog;
        atomic_store_explicit(&w->finished, true, memory_order_release);
    }
}

static bool start_library_scan_thread(LibraryScanWork *w) {
    if (w->started) return true;
    ueventCreate(&w->wake, true);
    ueventCreate(&w->decision, true);
    atomic_init(&w->stopping, false);
    Result rc = threadCreate(&w->thread, read_library_scan, w, NULL, 0x80000, 0x32, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&w->thread);
        if (R_FAILED(rc)) threadClose(&w->thread);
    }
    w->started = R_SUCCEEDED(rc);
    return w->started;
}

static void stop_library_scan(Browser *b, LibraryScanWork *w) {
    if (!w) return;
    if (w->started) {
        invalidate_library_scan(w);
        atomic_store_explicit(&w->stopping, true, memory_order_release);
        ueventSignal(&w->wake);
        threadWaitForExit(&w->thread);
        threadClose(&w->thread);
    }
    if (w->result && w->result->cache_generation > b->cache_generation)
        b->cache_generation = w->result->cache_generation;
    free_scan_result(w);
    *w = (LibraryScanWork){0};
}

static void apply_library_scan(Browser *b, Browser *result) {
    const size_t old_row = b->selected / GAME_COLUMNS;
    char archive_path[sizeof b->return_game] = {0};
    const bool archives_open = b->dialog == DIALOG_ARCHIVES;
    const size_t previous_archive_cursor = b->archive_cursor;
    if (archives_open && b->archive_indices && b->archive_cursor < b->archive_count) {
        const IzArchiveExcluded *excluded;
        const Entry *chosen = archive_entry(b, b->archive_cursor, &excluded);
        strcpy(archive_path, chosen->name);
    }
    const uint32_t offset = b->view == VIEW_LIBRARY ? library_focus_offset(b) : 0;
    char selected[sizeof b->return_game] = {0};
    uint64_t member = b->view == VIEW_LIBRARY && b->restore_game ? b->return_member :
        (b->selected < b->count && b->items[b->selected].collection ? b->items[b->selected].title_id : 0);
    if (b->view == VIEW_LIBRARY && b->restore_game)
        strcpy(selected, b->return_game);
    else if (b->selected < b->count)
        strcpy(selected, b->items[b->selected].name);
    size_t next = b->selected;
    Entry *retired = b->items;
    b->items = result->items;
    result->items = retired;
    b->count = result->count;
    b->capacity = result->capacity;
#ifdef BR_CARD_UI
    // A cached or partial index can omit the entire startup folder. Use the
    // fallback only for that preview. A completed scan settles the view.
    if (b->view==VIEW_LIBRARY && b->restore_card_view) {
        card_view=card_prefs.last;
        b->restore_card_view=!result->library_scan_complete;
    }
    apply_card_list(b);
#endif
    const Entry *entry = *selected ? find_member(b->items, b->count, selected, member) : NULL;
    if (entry)
        next = (size_t)(entry - b->items);
    else if (next >= b->count)
        next = b->count ? b->count - 1 : 0;
#ifdef BR_CARD_UI
    if (b->view==VIEW_LIBRARY && next<b->count && b->items[next].hidden) next=0;
#endif
    select_entry(b, next);
    if (b->view == VIEW_LIBRARY) {
        b->library_scan_complete = result->library_scan_complete;
        b->shortcuts_refresh_pending = result->library_scan_complete;
        if (result->library_scan_complete) {
            free(b->archive_excluded);
            b->archive_excluded = result->archive_excluded;
            b->archive_excluded_count = result->archive_excluded_count;
            result->archive_excluded = NULL;
            result->archive_excluded_count = 0;
        }
        b->library_column = next % GAME_COLUMNS;
        if (!apply_launch_focus(b)) {
            if (result->library_scan_complete) b->launch_focus.path[0] = 0;
            if (entry && next / GAME_COLUMNS != old_row) position_library_card(b, next, offset);
        }
        b->cover_warm = 0;
        b->restore_game = false;
        b->library_cache_filtered = result->library_cache_filtered;
        strcpy(b->switch_keys, result->switch_keys);
    }
    if (archives_open) {
        open_archives(b);
        b->archive_cursor = iz_archive_inventory_find(b->items, b->count,
            b->archive_excluded, b->archive_excluded_count, b->archive_indices,
            b->archive_count, archive_path, previous_archive_cursor);
    }
    if (!b->notice[0] && result->notice[0]) notice(b, result->notice);
}

static bool poll_library_scan(Browser *b, LibraryScanWork *w) {
    if (!b->scanning || !w) return false;
    if (w->retiring) {
        if (!atomic_load_explicit(&w->finished, memory_order_acquire)) return false;
        w->retiring = false;
        w->busy = false;
        w->copied = 0;
    }
    if (w->busy) {
        const bool current = !atomic_load_explicit(&w->canceled, memory_order_acquire) &&
            w->view == b->view &&
            (w->view == VIEW_LIBRARY || !strcmp(w->path, view_path(b))) &&
            (w->view != VIEW_FILES || w->show_all == b->show_all) &&
            (w->view != VIEW_SAVES || (w->switch_saves_active == b->switch_saves_active &&
                                       !strcmp(w->save_root, b->save_root)));
        if (current && atomic_load_explicit(&w->awaiting, memory_order_acquire) &&
            !atomic_exchange_explicit(&w->approved, true, memory_order_acq_rel))
            ueventSignal(&w->decision);
        if (!atomic_load_explicit(&w->finished, memory_order_acquire)) {
            const size_t found = current ? atomic_load_explicit(&w->found, memory_order_relaxed) : 0;
            // Save deletion confirms a displayed row. Publish that list only
            // after sorting and closing the underlying directory.
            const bool preview = current && w->view == VIEW_FILES && b->dialog != DIALOG_ARCHIVES && take_file_rows(b, w);
            const bool changed = preview || (!b->count && b->scan_count != found);
            b->scan_count = found;
            return changed;
        }
        Browser *result = w->result;
        if (result && result->cache_generation > b->cache_generation) b->cache_generation = result->cache_generation;
        const bool available = result != NULL;
        w->shortcut_path[0] = 0;
        if (current && available) {
#ifdef BR_PLAY_HISTORY
            if (w->read_reports && !br_reports.loaded) br_reports=br_scanned_reports;
#endif
            apply_library_scan(b, result);
        }
        w->retiring = true;
        atomic_store_explicit(&w->finished, false, memory_order_relaxed);
        ueventSignal(&w->wake);
        if (current) {
            b->scanning = false;
            if (!available) notice(b, ui_label("Could not start SD scan. Check the card and retry."));
            return true;
        }
        return false;
    }
    if (!start_library_scan_thread(w)) {
        b->scanning = false;
        notice(b, ui_label("Could not start SD scan. Check the card and retry."));
        return true;
    }
    if (!w->copied) {
        free(w->baseline);
        w->baseline = NULL;
        w->count = b->view == VIEW_LIBRARY && !w->shortcut_path[0] ? b->count : 0;
        if (w->count) {
            if (w->count <= SIZE_MAX / sizeof *w->baseline) w->baseline = malloc(w->count * sizeof *w->baseline);
            if (!w->baseline) {
                b->scanning = false;
                notice(b, ui_label("Not enough memory. Close other apps and retry."));
                return true;
            }
        }
    }
    const size_t left = w->count - w->copied, n = left < 32 ? left : 32;
    if (n) memcpy(w->baseline + w->copied, b->items + w->copied, n * sizeof *w->baseline);
#ifdef BR_CARD_UI
    for (size_t i=0;i<n;i++) br_card_strip(w->baseline+w->copied+i);
#endif
    w->copied += n;
    if (w->copied < w->count) return false;
    w->self = b->self;
#ifdef BR_PLAY_HISTORY
    w->read_reports=b->view==VIEW_LIBRARY && !w->shortcut_path[0] && !br_reports.loaded;
#endif
    w->view = b->view;
    if (w->view != VIEW_LIBRARY) strcpy(w->path, view_path(b));
    if (w->view == VIEW_FILES) {
        strcpy(w->keys, b->switch_keys);
        w->show_all = b->show_all;
    } else if (w->view == VIEW_SAVES) {
        strcpy(w->save_root, b->save_root);
        w->switch_saves_active = b->switch_saves_active;
    }
    w->next_preview = 1;
    atomic_store(&w->preview_ready, false);
    strcpy(w->cache, b->cache_dir);
    w->cache_generation = b->cache_generation;
    w->filtered = b->library_cache_filtered;
    atomic_store(&w->found, 0);
    atomic_store(&w->canceled, false);
    atomic_store(&w->awaiting, false);
    atomic_store(&w->approved, false);
    atomic_store(&w->finished, false);
    w->busy = true;
    ueventSignal(&w->wake);
    return false;
}
