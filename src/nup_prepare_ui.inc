#define NUP_PREPARED_ROOT IZ_SHARED_DATA "/games"

static bool nup_prepare_parent(const char *path) {
    struct stat status;
    return (!mkdir(path, 0777) || errno == EEXIST) &&
        !lstat(path, &status) && S_ISDIR(status.st_mode);
}

static void nup_prepare_worker(void *user) {
    Browser *b = user;
    if (b->nup_retiring) {
        b->nup_retired = (b->nup_unready ? iz_layered_retire_published_nup : iz_layered_retire_nup_orphan)(
            b->nup_source, b->nup_target,
            b->options_game.title_id, b->nup_retained, sizeof b->nup_retained,
            b->nup_message, sizeof b->nup_message);
        if (!b->nup_retired && !b->nup_message[0])
            snprintf(b->nup_message, sizeof b->nup_message, "Could not preserve the unfinished NUP folder.");
    } else if (b->nup_starting) {
        if (!iz_layered_unpack_nup(b->nup_source, b->nup_target, b->options_game.title_id,
                                   b->nup_message, sizeof b->nup_message) && !b->nup_message[0])
            snprintf(b->nup_message, sizeof b->nup_message, "Could not start NUP preparation.");
    } else {
        if (!iz_layered_plan_nup(b->nup_source, b->nup_target, b->options_game.title_id,
                                 &b->nup_needed, b->nup_message, sizeof b->nup_message) && !b->nup_message[0])
            snprintf(b->nup_message, sizeof b->nup_message, "Could not check the NUP.");
        b->nup_free_known = iz_layered_free_space(&b->nup_free);
    }
    atomic_store_explicit(&b->nup_done, true, memory_order_release);
}

enum { NUP_CHECK, NUP_START, NUP_RETIRE };

static bool nup_prepare_begin(Browser *b, unsigned action) {
    b->nup_checking = action == NUP_CHECK;
    b->nup_starting = action == NUP_START;
    b->nup_retiring = action == NUP_RETIRE;
    b->nup_retired = false;
    b->nup_message[0] = 0;
    atomic_init(&b->nup_done, false);
    Result rc = threadCreate(&b->nup_thread, nup_prepare_worker, b, NULL, 0x80000, 0x30, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&b->nup_thread);
        if (R_FAILED(rc)) threadClose(&b->nup_thread);
    }
    if (R_FAILED(rc)) {
        b->nup_checking = b->nup_starting = b->nup_retiring = false;
        snprintf(b->nup_message, sizeof b->nup_message, "Could not start the NUP task (0x%x).", rc);
        return false;
    }
    return true;
}

static void open_nup_prepare(Browser *b) {
    b->nup_source[0] = b->nup_target[0] = b->nup_retained[0] = b->nup_message[0] = 0;
    b->nup_needed = b->nup_free = b->nup_shown = 0;
    b->nup_orphan = (IzNupOrphan){0};
    b->nup_progress = (IzLayeredProgress){0};
    b->nup_free_known = b->nup_ready = b->nup_running = b->nup_finished = b->nup_success = false;
    b->nup_existing = b->nup_unready = b->nup_retirable = b->nup_checking = b->nup_starting = b->nup_retiring = b->nup_retired =
        b->nup_back_requested = b->nup_cancel_requested = false;
    b->dialog = DIALOG_NUP_PREPARE;
    if (!join_path(b->nup_source, view_path(b), b->options_game.name)) {
        snprintf(b->nup_message, sizeof b->nup_message, "The NUP source path is too long.");
        return;
    }
    snprintf(b->nup_target, sizeof b->nup_target, NUP_PREPARED_ROOT "/%016llx",
             (unsigned long long)(b->options_game.title_id & ~UINT64_C(0xfff)));
    if (!nup_prepare_parent(IZ_SHARED_DATA) || !nup_prepare_parent(NUP_PREPARED_ROOT)) {
        snprintf(b->nup_message, sizeof b->nup_message, "Could not create the prepared games directory on microSD.");
        return;
    }
    struct stat status;
    if (!lstat(b->nup_target, &status)) {
        IzLayeredMetadata metadata;
        b->nup_existing = S_ISDIR(status.st_mode) && iz_layered_folder(b->nup_target, &metadata) &&
            metadata.title == b->options_game.title_id;
        b->nup_unready = S_ISDIR(status.st_mode) && iz_layered_incomplete_preparation(b->nup_target);
        b->nup_retirable = b->nup_unready && iz_layered_recoverable_nup(
            b->nup_source, b->nup_target, b->options_game.title_id);
        snprintf(b->nup_message, sizeof b->nup_message, "%s",
                 b->nup_existing ? "Prepared LayeredFS folder is ready." :
                 b->nup_unready ? "An interrupted NUP folder was preserved. Review it before retrying." :
                 "The destination already contains another folder or file. Inspect it in Files.");
        return;
    }
    if (errno != ENOENT) {
        snprintf(b->nup_message, sizeof b->nup_message, "Could not check the prepared games directory.");
        return;
    }
    nup_prepare_begin(b, NUP_CHECK);
}

static void nup_prepare_open_layered(Browser *b, const char *self, bool mods) {
    IzLayeredMetadata metadata;
    if (!iz_layered_folder(b->nup_target, &metadata) || metadata.title != b->options_game.title_id) {
        b->nup_success = b->nup_existing = false;
        snprintf(b->nup_message, sizeof b->nup_message, "The prepared LayeredFS folder changed. Inspect it in Files.");
        return;
    }
    Entry prepared = b->options_game;
    prepared.nup = prepared.archive = prepared.switch1 = prepared.needs_exefs = false;
    prepared.loose = prepared.layered_only = true;
    prepared.bytes = metadata.bytes;
    prepared.title_id = metadata.title;
    const unsigned selected = b->game_option;
    if (mods) b->game_option = GAME_OPTION_MODS;
    open_layered(b, self, b->nup_target, &prepared, mods);
    b->game_option = selected;
}

static bool update_nup_prepare(Browser *b, Scan *scan, const char *self, u64 keys) {
    if (b->nup_checking || b->nup_starting || b->nup_retiring) {
        if (keys & HidNpadButton_B) {
            b->nup_back_requested = true;
            if (!b->nup_retiring) b->nup_cancel_requested = true;
        }
        if (!atomic_load_explicit(&b->nup_done, memory_order_acquire)) return (keys & HidNpadButton_B) != 0;
        const bool start = b->nup_starting;
        const bool retiring = b->nup_retiring;
        threadWaitForExit(&b->nup_thread);
        threadClose(&b->nup_thread);
        b->nup_checking = b->nup_starting = b->nup_retiring = false;
        if (retiring) {
            if (b->nup_retired) {
                b->nup_orphan = (IzNupOrphan){0};
                b->nup_unready = b->nup_retirable = false;
                if (!b->nup_back_requested) nup_prepare_begin(b, NUP_CHECK);
            } else {
                b->nup_unready = iz_layered_incomplete_preparation(b->nup_target);
                b->nup_retirable = b->nup_unready && iz_layered_recoverable_nup(
                    b->nup_source, b->nup_target, b->options_game.title_id);
                if (!b->nup_unready && !b->nup_retained[0]) {
                    b->nup_orphan = (IzNupOrphan){0};
                    iz_layered_nup_orphan(b->nup_target, &b->nup_orphan);
                }
            }
        } else if (start && !b->nup_message[0]) {
            b->nup_running = true;
            appletSetAutoSleepDisabled(true);
            if (b->nup_cancel_requested) iz_layered_cancel();
        } else if (!start) {
            b->nup_ready = !b->nup_message[0];
            if (!b->nup_ready) iz_layered_nup_orphan(b->nup_target, &b->nup_orphan);
        }
        if (b->nup_back_requested && !b->nup_running) {
            if (!b->nup_message[0]) b->dialog = DIALOG_OPTIONS;
            b->nup_back_requested = b->nup_cancel_requested = false;
        }
        return true;
    }
    if (b->nup_running) {
        if (keys & HidNpadButton_B) {
            b->nup_cancel_requested = true;
            iz_layered_cancel();
        }
        IzLayeredProgress progress;
        iz_layered_poll(&progress);
        const bool changed = progress.finished || strcmp(progress.stage, b->nup_progress.stage) ||
            (progress.done >> 20) != (b->nup_shown >> 20);
        b->nup_progress = progress;
        b->nup_shown = progress.done;
        if (progress.finished) {
            b->nup_running = false;
            b->nup_finished = true;
            b->nup_ready = false;
            appletSetAutoSleepDisabled(false);
            iz_layered_clear();
            IzLayeredMetadata metadata;
            const bool readable = iz_layered_folder(b->nup_target, &metadata) &&
                metadata.title == b->options_game.title_id;
            b->nup_success = !progress.error[0] && readable;
            b->nup_existing = !b->nup_success && readable;
            b->nup_unready = !readable && iz_layered_incomplete_preparation(b->nup_target);
            b->nup_retirable = b->nup_unready && iz_layered_recoverable_nup(
                b->nup_source, b->nup_target, b->options_game.title_id);
            snprintf(b->nup_message, sizeof b->nup_message, "%s", b->nup_success ?
                     "Prepared LayeredFS folder is ready. The original NUP was kept." :
                     progress.error[0] ? progress.error : "The prepared folder could not be verified.");
            bool clean_cancel = false;
            if (b->nup_success) b->transfer_refresh = true;
            else if (!b->nup_existing && !b->nup_unready) {
                const bool checked = iz_layered_nup_orphan(b->nup_target, &b->nup_orphan);
                clean_cancel = progress.cancelled && checked && !b->nup_orphan.present;
                if (progress.cancelled && !checked)
                    snprintf(b->nup_message, sizeof b->nup_message,
                             "Preparation cancelled. Could not check for unfinished files beside %s.", b->nup_target);
            }
            if (b->nup_back_requested && (b->nup_success || clean_cancel)) b->dialog = DIALOG_OPTIONS;
            b->nup_back_requested = b->nup_cancel_requested = false;
        }
        return changed || (keys & HidNpadButton_B) != 0;
    }
    if (keys & HidNpadButton_B) { b->dialog = DIALOG_OPTIONS; return true; }
    if ((keys & HidNpadButton_X) && (b->nup_unready || b->nup_orphan.present || b->nup_retained[0])) {
        const char *inspect = b->nup_retained[0] ? b->nup_retained :
                              b->nup_unready ? b->nup_target : b->nup_orphan.path;
        const char *slash = strrchr(inspect, '/');
        if (!slash) return false;
        snprintf(b->path, sizeof b->path, "%.*s", (int)(slash - inspect), inspect);
        b->show_all = true;
        b->dialog = DIALOG_NONE;
        switch_view(b, scan, VIEW_FILES);
        return true;
    }
    if ((keys & HidNpadButton_A) && b->nup_orphan.present && b->nup_orphan.verified &&
        b->nup_orphan.count == 1) {
        b->nup_ready = b->nup_back_requested = false;
        nup_prepare_begin(b, NUP_RETIRE);
        return true;
    }
    if ((keys & HidNpadButton_A) && b->nup_retirable) {
        b->nup_ready = b->nup_back_requested = false;
        nup_prepare_begin(b, NUP_RETIRE);
        return true;
    }
    if ((b->nup_success || b->nup_existing) && (keys & (HidNpadButton_A | HidNpadButton_Y))) {
        nup_prepare_open_layered(b, self, (keys & HidNpadButton_Y) != 0);
        return true;
    }
    if ((keys & HidNpadButton_A) && b->nup_ready) {
        b->nup_ready = false;
        b->nup_cancel_requested = b->nup_back_requested = false;
        nup_prepare_begin(b, NUP_START);
        return true;
    }
    return false;
}
