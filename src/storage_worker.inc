static bool storage_report_progress(void *context, uint64_t bytes) {
    Browser *b = context;
    atomic_store(&b->storage_progress, bytes);
    return !atomic_load(&b->storage_cancel);
}

static void storage_measure(Browser *b);

static void storage_run_worker(void *context) {
    Browser *b = context;
    const uint64_t title = b->options_game.title_id & ~UINT64_C(0xfff);
    if (b->storage_action == STORAGE_SCAN) storage_measure(b);
    else if (b->storage_action == STORAGE_VERIFY)
        iz_storage_verify_kit(b->storage_import, b->storage_target, title, storage_report_progress, b, &b->storage_check);
    else
        iz_storage_cleanup(b->storage_import, b->storage_target, title, b->storage_action == STORAGE_UNDO,
                           storage_report_progress, b, &b->storage_check);
    atomic_store(&b->storage_done, true);
}

static void storage_begin_worker(Browser *b) {
    atomic_init(&b->storage_cancel, false);
    atomic_init(&b->storage_done, false);
    atomic_init(&b->storage_progress, 0);
    b->storage_shown = 0;
    if (b->storage_action != STORAGE_SCAN) b->storage_check = (IzKitCheck){0};
    Result rc = threadCreate(&b->storage_thread, storage_run_worker, b, NULL, 0x20000, 0x30, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&b->storage_thread);
        if (R_FAILED(rc)) threadClose(&b->storage_thread);
    }
    b->storage_verifying = R_SUCCEEDED(rc);
    if (!b->storage_verifying) {
        b->storage_scan = false;
        b->storage_check = (IzKitCheck){0};
        strcpy(b->storage_check.message, "Could not start the file check. Press X to retry.");
        if (b->storage_action == STORAGE_SCAN) {
            b->storage_target[0] = 0;
            b->storage = (IzStorageReport){0};
            for (size_t i=0; i<IZ_STORAGE_GROUPS; ++i) b->storage.groups[i].incomplete = true;
        }
    }
}

static void storage_join_worker(Browser *b, bool cancel) {
    if (cancel) atomic_store(&b->storage_cancel, true);
    threadWaitForExit(&b->storage_thread);
    threadClose(&b->storage_thread);
    b->storage_verifying = false;
}

static bool storage_worker_update(Browser *b, u64 keys) {
    if (keys & HidNpadButton_B) atomic_store(&b->storage_cancel, true);
    if (atomic_load(&b->storage_done)) {
        storage_join_worker(b, false);
        if (b->storage_action == STORAGE_SCAN) {
            b->storage_scan = false;
            if (atomic_load(&b->storage_cancel)) b->dialog = DIALOG_OPTIONS;
        } else if (b->storage_action != STORAGE_VERIFY) b->storage_scan = true;
        return true;
    }
    uint64_t seen = atomic_load(&b->storage_progress);
    if ((seen >> 20) != (b->storage_shown >> 20)) { b->storage_shown = seen; return true; }
    return false;
}
