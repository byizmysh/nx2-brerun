// Compiled with the threaded SD adapter in series_library_scan.py.
static void test_shortcut_start(void) {
    Entry *items = NULL;
    size_t count = 0;
    uint64_t generation = 0;
    assert(iz_library_cache_read("cache", &items, &count, &generation) && count == 8);
    const Entry *game = find_game(items, count, "Games/fresh.nup");
    assert(game);
    IzShortcuts catalog = {.count = 1};
    IzShortcut *e = catalog.entries;
    describe_shortcut(game, e);
    assert(!compatible_shortcut_provider("other"));
    assert(!compatible_shortcut_provider("1.4-1"));
    assert(!compatible_shortcut_provider("1.3-66"));
    assert(iz_shortcuts_publish(&catalog, "1.3-64"));
    hb_entry=*e;
    free(items);
    for (unsigned mode = 0; mode < 9; ++mode) {
        LibraryScanWork w = {0};
        Scan scan = {.coordinator = &w};
        Browser b = {.view = VIEW_LIBRARY, .self = "fixture"};
        strcpy(b.cache_dir,"cache");
        ShortcutStart start = {0};
        const unsigned prior = launches, before = opens;
        assert(!begin_shortcut(&b, &start, "bad-id"));
        notice(&b, NULL);
        char request[48];
        snprintf(request,sizeof request,BR_HB_REQUEST "%s",e->id);
        assert(!begin_shortcut(&b,&start,request));
        notice(&b,NULL);
        b.original_global_settings.hb_all=true;
        b.shortcut_launch = begin_shortcut(&b, &start, mode==8 ? request : e->id);
        assert(b.shortcut_launch && !b.items && !b.count);
        b.dialog = DIALOG_LAYERED_WAIT;
        b.layered_work.action = LAYERED_RESTORE;
        assert(advance_shortcut(&b, &scan, NULL, &start, HidNpadButton_A, true));
        assert(!b.scanning && !b.dialog && b.transfer_refresh);
        if (mode == 1) b.recovery_retry = true;
        if (mode == 3) b.cache_dir[0] = 0;  // no cache, one full search
        if (mode == 4) {
            e->available = 0;
            assert(iz_shortcuts_publish(&catalog, IZ_NUP_VERSION));
        }
        if (mode == 5) atomic_store(&deny_start, true);
        if (mode == 6) {
            e->revision[0] = e->revision[0] == '1' ? '0' : '1';
            assert(iz_shortcuts_publish(&catalog, IZ_NUP_VERSION));
        }
        if (mode == 7) assert(!rename("sdmc:/Games/fresh.nup","sdmc:/Games/other.nup"));
        if (mode == 8) assert(!rename("sdmc:/Games/other.nup","sdmc:/Games/fresh.nup"));
        for (int i = 0; i < 5000 && b.shortcut_launch && !b.exit_requested; ++i) {
            advance_shortcut(&b, &scan, NULL, &start, mode == 2 ? HidNpadButton_B : HidNpadButton_A, false);
            rest(1);
        }
        assert(!b.shortcut_launch || b.exit_requested);
        assert(launches == prior + (mode == 0 || mode == 3 || mode == 8));
        if (mode == 0) assert(!b.library_scan_complete && b.count == 1 && !b.transfer_refresh);
        if (mode == 2) assert(b.settings_exit && b.exit_requested);
        if (mode == 3 || mode == 7) assert(b.library_scan_complete && opens > before);
        if (mode <= 2 || mode == 4 || mode == 5) assert(before == opens);
        if (mode >= 4 && mode != 8) assert(b.notice[0] && !b.exit_requested);
        stop_library_scan(&b, &w);
        free(b.items);
        free(b.archive_excluded);
        if (mode == 4 || mode == 6) {
            *e = start.entry;
            assert(iz_shortcuts_publish(&catalog, IZ_NUP_VERSION));
        }
        atomic_store(&deny_start, false);
    }
    puts("IZ2S startup passed for targeted launch, recovery, cancellation, full search, revoked and stale IDs, worker failure and missing files.");
}
