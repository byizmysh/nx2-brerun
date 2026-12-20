static const uint64_t sd_part_sizes[] = {
    UINT64_C(512) << 20, UINT64_C(1024) << 20,
    UINT64_C(2048) << 20, UINT64_C(3072) << 20,
};

static bool sd_parts_name(Browser *b) {
    size_t base = 0;
    size_t stem = iz_sd_nup_stem(b->parts_source, b->parts_join);
    if (!stem && !iz_archive_kind(b->parts_source, &base)) return false;
    const char *suffix = stem ? ".nup" : b->parts_source + base - 4;
    if (!stem) stem = base - 4;
    int length;
    if (b->parts_join) {
        if (b->parts_name_index)
            length = snprintf(b->parts_target, sizeof b->parts_target, "%.*s.joined-%u%.*s",
                              (int)stem, b->parts_source, b->parts_name_index + 1,
                              4, suffix);
        else
            length = snprintf(b->parts_target, sizeof b->parts_target, "%.*s.joined%.*s",
                              (int)stem, b->parts_source, 4, suffix);
    } else if (b->parts_name_index)
        length = snprintf(b->parts_target, sizeof b->parts_target, "%s.parts-%u",
                          b->parts_source, b->parts_name_index + 1);
    else length = snprintf(b->parts_target, sizeof b->parts_target, "%s.parts", b->parts_source);
    return length > 0 && (size_t)length < sizeof b->parts_target;
}

static void open_sd_parts(Browser *b) {
    b->parts_source[0] = b->parts_target[0] = 0;
    if (b->options_from_layered)
        snprintf(b->parts_source, sizeof b->parts_source, "%s", b->layered.path);
    else if (!join_path(b->parts_source, view_path(b), b->options_game.name)) b->parts_source[0] = 0;
    b->parts_join = b->options_game.split;
    b->parts_running = b->parts_finished = b->parts_pending_exists = b->parts_allow_large = false;
    b->parts_name_index = 0;
    b->parts_size_index = 2;
    b->parts_shown = b->parts_total = 0;
    b->parts_result = (IzSdPartsResult){0};
    if (!b->parts_source[0] || !sd_parts_name(b)) b->parts_target[0] = 0;
    // Opening every part here used to block input. Only the worker scans the real files.
    b->parts_total = b->options_game.bytes;
    b->dialog = DIALOG_SD_PARTS;
}

static bool sd_parts_progress(void *user, uint64_t bytes, uint64_t total) {
    Browser *b = user;
    atomic_store(&b->parts_verified_size, total / 3);
    atomic_store(&b->parts_progress, bytes);
    return !atomic_load(&b->parts_stop);
}

static void sd_parts_worker(void *user) {
    Browser *b = user;
    if (b->parts_join)
        iz_sd_parts_join_ex(b->parts_source, b->parts_target, b->parts_allow_large,
                            sd_parts_progress, b, &b->parts_result);
    else
        iz_sd_parts_split(b->parts_source, b->parts_target, sd_part_sizes[b->parts_size_index],
                          sd_parts_progress, b, &b->parts_result);
    atomic_store(&b->parts_done, true);
}

static void sd_parts_begin(Browser *b) {
    b->parts_result = (IzSdPartsResult){0};
    b->parts_pending_exists = false;
    if (!b->parts_target[0]) {
        b->parts_result.status = IZ_SD_PARTS_INVALID;
        b->parts_finished = true;
        return;
    }
    atomic_init(&b->parts_stop, false);
    atomic_init(&b->parts_done, false);
    b->parts_started = armGetSystemTick();
    atomic_init(&b->parts_verified_size,0);
    atomic_init(&b->parts_progress, 0);
    b->parts_shown = 0;
    Result rc = threadCreate(&b->parts_thread, sd_parts_worker, b, NULL, 0x20000, 0x30, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&b->parts_thread);
        if (R_FAILED(rc)) threadClose(&b->parts_thread);
    }
    b->parts_running = R_SUCCEEDED(rc);
    if (!b->parts_running) {
        b->parts_result.status = IZ_SD_PARTS_IO_ERROR;
        b->parts_finished = true;
    }
}

static void sd_parts_join_worker(Browser *b, bool stop) {
    if (!b->parts_running) return;
    if (stop) atomic_store(&b->parts_stop, true);
    threadWaitForExit(&b->parts_thread);
    threadClose(&b->parts_thread);
    b->parts_running = false;
    b->parts_finished = true;
    struct stat status;
    b->parts_pending_exists = b->parts_result.pending[0] &&
        !lstat(b->parts_result.pending, &status);
    b->transfer_refresh = true;
}

static bool update_sd_parts(Browser *b, Scan *scan, u64 keys) {
    if (b->parts_running) {
        if (keys & HidNpadButton_B) atomic_store(&b->parts_stop, true);
        if (atomic_load(&b->parts_done)) { sd_parts_join_worker(b, false); return true; }
        const uint64_t seen = atomic_load(&b->parts_progress);
        const uint64_t size = atomic_load(&b->parts_verified_size);
        if (size && (size != b->parts_total || (seen >> 20) != (b->parts_shown >> 20) ||
                     seen/size != b->parts_shown/size)) {
            b->parts_total = size;
            b->parts_shown = seen;
            return true;
        }
        return (keys & HidNpadButton_B) != 0;
    }
    if (keys & HidNpadButton_B) { b->dialog = DIALOG_OPTIONS; return true; }
    if (b->parts_finished) {
        if ((keys & HidNpadButton_A) && b->parts_result.status == IZ_SD_PARTS_LARGE_CONFIRM) {
            b->parts_allow_large = true;
            sd_parts_begin(b);
            return true;
        }
        if ((keys & HidNpadButton_X) && b->parts_pending_exists) {
            char folder[512];
            snprintf(folder, sizeof folder, "%s", b->parts_result.pending);
            struct stat status;
            if (lstat(folder, &status)) return false;
            if (!S_ISDIR(status.st_mode)) {
                char *slash = strrchr(folder, '/');
                if (!slash) return false;
                *slash = 0;
            }
            snprintf(b->path, sizeof b->path, "%s", folder);
            b->show_all = true;
            b->dialog = DIALOG_NONE;
            switch_view(b, scan, VIEW_FILES);
            return true;
        }
        if ((keys & HidNpadButton_Y) && b->parts_result.status != IZ_SD_PARTS_OK && b->parts_name_index < 98) {
            ++b->parts_name_index;
            if (!sd_parts_name(b)) b->parts_target[0] = 0;
            b->parts_finished = false;
            b->parts_pending_exists = false;
            b->parts_allow_large = false;
            return true;
        }
        return false;
    }
    if (!b->parts_join && (keys & HidNpadButton_L) && b->parts_size_index) {
        --b->parts_size_index;
        return true;
    }
    if (!b->parts_join && (keys & HidNpadButton_R) && b->parts_size_index + 1 <
        sizeof sd_part_sizes / sizeof *sd_part_sizes) {
        ++b->parts_size_index;
        return true;
    }
    if (keys & HidNpadButton_A) { sd_parts_begin(b); return true; }
    return false;
}
