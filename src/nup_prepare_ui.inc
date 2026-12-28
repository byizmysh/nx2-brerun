#define NUP_PREPARED_ROOT IZ_SHARED_DATA "/games"

static bool nup_prepare_parent(const char *path) {
    struct stat status;
    return (!mkdir(path, 0777) || errno == EEXIST) &&
        !lstat(path, &status) && S_ISDIR(status.st_mode);
}

static bool nup_prepare_stopped(void *user) {
    Browser *b = user;
    return atomic_load_explicit(&b->nup_stop, memory_order_relaxed);
}

static void nup_prepare_worker(void *user) {
    Browser *b = user;
    if (!b->nup_verifying && (lfs_in_place() || lfs_language_pending() || iz_return_pending())) {
        snprintf(b->nup_message, sizeof b->nup_message, "Reopen BreRun to finish LayeredFS recovery first.");
        atomic_store_explicit(&b->nup_done, true, memory_order_release);
        return;
    }
    if (b->nup_retiring) {
        b->nup_retired = (b->nup_rebuilding ? iz_layered_retain_damaged_nup :
            b->nup_unready ? iz_layered_retire_published_nup : iz_layered_retire_nup_orphan)(
            b->nup_source, b->nup_target,
            b->nup_entry.title_id, b->nup_retained, sizeof b->nup_retained,
            b->nup_message, sizeof b->nup_message);
        if (!b->nup_retired && !b->nup_message[0])
            snprintf(b->nup_message, sizeof b->nup_message, "Could not preserve the unfinished NUP folder.");
    } else if (b->nup_verifying) {
        iz_layered_verify_nup_romfs(b->nup_source, b->nup_target, b->nup_entry.title_id,
                                    b->nup_message, sizeof b->nup_message);
    } else if (b->nup_starting && b->nup_unready) {
        if (!b->nup_retirable ||
            (!iz_layered_finish_nup(b->nup_source, b->nup_target, b->nup_entry.title_id,
                                    b->nup_message, sizeof b->nup_message) && !b->nup_message[0]))
            snprintf(b->nup_message, sizeof b->nup_message, "Could not verify the interrupted folder. All files were kept.");
    } else if (b->nup_starting) {
        if (!iz_layered_start_checked_nup(b->nup_source, b->nup_target, b->nup_entry.title_id,
                                          b->nup_needed, nup_prepare_stopped, b,
                                          b->nup_message, sizeof b->nup_message) && !b->nup_message[0])
            snprintf(b->nup_message, sizeof b->nup_message, "Could not start NUP preparation.");
    } else {
        b->nup_existing = b->nup_unready = b->nup_retirable = b->nup_rebuildable = false;
        b->nup_host_unavailable = false;
        if (b->nup_intent == NUP_INTENT_PLAY) {
            LfsSupport support;
            lfs_support(&support);
            if (!support.usable) {
                b->nup_host_unavailable = true;
                snprintf(b->nup_message, sizeof b->nup_message, "%s", support.why);
                atomic_store_explicit(&b->nup_done, true, memory_order_release);
                return;
            }
        }
        if (!nup_prepare_parent(IZ_SHARED_DATA) || !nup_prepare_parent(NUP_PREPARED_ROOT)) {
            snprintf(b->nup_message, sizeof b->nup_message, "Could not open the prepared games directory on microSD.");
            atomic_store_explicit(&b->nup_done, true, memory_order_release);
            return;
        }
        if (!iz_layered_nup_target(b->nup_source, NUP_PREPARED_ROOT, b->nup_entry.title_id,
                                  b->nup_checked_target, sizeof b->nup_checked_target)) {
            snprintf(b->nup_message, sizeof b->nup_message, "Could not identify the selected NUP version. Check its files and retry.");
            atomic_store_explicit(&b->nup_done, true, memory_order_release);
            return;
        }
        if (b->nup_after_prepare && strcmp(b->nup_target, b->nup_checked_target)) {
            b->nup_checked_target[0] = 0;
            snprintf(b->nup_message, sizeof b->nup_message, "The original NUP changed during preparation. Reopen Play options to check it.");
            atomic_store_explicit(&b->nup_done, true, memory_order_release);
            return;
        }
        const char *target = b->nup_checked_target;
        struct stat status;
        if (!lstat(target, &status)) {
            b->nup_existing = S_ISDIR(status.st_mode) && iz_layered_prepared_nup(
                b->nup_source, target, b->nup_entry.title_id, &b->nup_metadata);
            b->nup_unready = S_ISDIR(status.st_mode) && iz_layered_incomplete_preparation(target);
            b->nup_retirable = b->nup_unready && iz_layered_recoverable_nup(
                b->nup_source, target, b->nup_entry.title_id);
            b->nup_rebuildable = !b->nup_existing && !b->nup_unready &&
                iz_layered_nup_rebuildable(b->nup_source, target, b->nup_entry.title_id);
            snprintf(b->nup_message, sizeof b->nup_message, "%s",
                     b->nup_existing ? "Prepared LayeredFS folder is ready." :
                     b->nup_unready ? "An interrupted NUP folder was preserved. Review it before retrying." :
                     b->nup_rebuildable ? "The prepared RomFS needs rebuilding." :
                     "This folder could not be matched to the selected NUP. Its files were kept.");
        } else if (errno != ENOENT) {
            snprintf(b->nup_message, sizeof b->nup_message, "Could not check the prepared games directory.");
        } else if (b->nup_after_prepare) {
            snprintf(b->nup_message, sizeof b->nup_message, "The prepared folder could not be verified.");
        } else {
            if (!iz_layered_check_nup(b->nup_source, target, b->nup_entry.title_id,
                                     &b->nup_needed, nup_prepare_stopped, b,
                                     b->nup_message, sizeof b->nup_message) && !b->nup_message[0])
                snprintf(b->nup_message, sizeof b->nup_message, "Could not check the NUP.");
            if (!nup_prepare_stopped(b)) b->nup_free_known = iz_layered_free_space(&b->nup_free);
        }
    }
    atomic_store_explicit(&b->nup_done, true, memory_order_release);
}

enum { NUP_CHECK, NUP_START, NUP_RETIRE, NUP_VERIFY, NUP_REBUILD };

static bool nup_prepare_begin(Browser *b, unsigned action) {
    b->nup_checking = action == NUP_CHECK;
    b->nup_verifying = action == NUP_VERIFY;
    b->nup_starting = action == NUP_START || b->nup_verifying;
    b->nup_rebuilding = action == NUP_REBUILD;
    b->nup_retiring = action == NUP_RETIRE || b->nup_rebuilding;
    b->nup_retired = false;
    b->nup_message[0] = 0;
    if (b->nup_checking) {
        b->nup_checked_target[0] = 0;
        b->nup_check_retry = false;
    }
    atomic_init(&b->nup_done, false);
    atomic_init(&b->nup_stop, false);
    Result rc = threadCreate(&b->nup_thread, nup_prepare_worker, b, NULL, 0x80000, 0x30, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&b->nup_thread);
        if (R_FAILED(rc)) threadClose(&b->nup_thread);
    }
    if (R_FAILED(rc)) {
        b->nup_checking = b->nup_starting = b->nup_retiring = b->nup_verifying = false;
        snprintf(b->nup_message, sizeof b->nup_message, "Could not start the NUP task (0x%x).", rc);
        return false;
    }
    return true;
}

static void open_nup_prepare(Browser *b, unsigned intent) {
    b->nup_parent = b->dialog;
    b->nup_intent = intent;
    b->nup_entry = b->options_game;
    b->nup_after_prepare = b->nup_host_unavailable = b->nup_check_retry = false;
    b->nup_source[0] = b->nup_target[0] = b->nup_retained[0] = b->nup_message[0] = 0;
    b->nup_needed = b->nup_free = b->nup_shown = 0;
    b->nup_orphan = (IzNupOrphan){0};
    b->nup_progress = (IzLayeredProgress){0};
    b->nup_free_known = b->nup_ready = b->nup_running = b->nup_finished = b->nup_success = false;
    b->nup_existing = b->nup_unready = b->nup_retirable = b->nup_checking = b->nup_starting = b->nup_retiring = b->nup_retired =
        b->nup_back_requested = b->nup_cancel_requested = false;
    b->nup_verifying = b->nup_verify_failed = b->nup_rebuildable = b->nup_rebuilding = b->nup_rebuild_confirm = false;
    b->dialog = DIALOG_NUP_PREPARE;
    if (!join_path(b->nup_source, view_path(b), b->nup_entry.name)) {
        snprintf(b->nup_message, sizeof b->nup_message, "The NUP source path is too long.");
        return;
    }
    nup_prepare_begin(b, NUP_CHECK);
}

static void nup_prepare_open_layered(Browser *b, const char *self, bool mods) {
    const IzLayeredMetadata *metadata = &b->nup_metadata;
    Entry prepared = b->nup_entry;
    prepared.nup = prepared.archive = prepared.switch1 = prepared.needs_exefs = prepared.directory = false;
    prepared.loose = prepared.layered_only = true;
    prepared.switch2_edition = metadata->kind == 3;
    prepared.bytes = metadata->bytes;
    prepared.title_id = metadata->title;
    const unsigned selected = b->game_option;
    const bool settings = b->nup_intent == NUP_INTENT_SETTINGS;
    if (mods) {
        b->game_option = GAME_OPTION_MODS;
        if (b->nup_intent == NUP_INTENT_MODS) b->dialog = b->nup_parent;
    } else if (settings) {
        b->game_option = GAME_OPTION_LAUNCH;
        b->dialog = b->nup_parent;
    }
    open_layered(b, self, b->nup_target, &prepared, mods || settings);
    b->game_option = selected;
}

static void nup_play_direct_once(Browser *b, const char *self) {
    if (lfs_in_place() || lfs_language_pending() || iz_return_pending()) {
        notice(b, "Reopen BreRun to finish LayeredFS recovery before playing.");
        return;
    }
    queue_direct(b, self, b->nup_source, b->nup_entry.title_id, NULL);
}

static bool update_nup_prepare(Browser *b, Scan *scan, const char *self, u64 keys) {
    if (b->nup_checking || b->nup_starting || b->nup_retiring) {
        if (keys & HidNpadButton_B) {
            b->nup_back_requested = true;
            if (!b->nup_retiring) {
                b->nup_cancel_requested = true;
                atomic_store_explicit(&b->nup_stop, true, memory_order_relaxed);
            }
        }
        if (!atomic_load_explicit(&b->nup_done, memory_order_acquire)) return (keys & HidNpadButton_B) != 0;
        const bool start = b->nup_starting;
        const bool retiring = b->nup_retiring;
        threadWaitForExit(&b->nup_thread);
        threadClose(&b->nup_thread);
        b->nup_checking = b->nup_starting = b->nup_retiring = false;
        if (retiring) {
            const bool rebuilding = b->nup_rebuilding;
            b->nup_rebuilding = false;
            if (b->nup_retired) {
                b->nup_existing = b->nup_success = b->nup_after_prepare = false;
                b->nup_orphan = (IzNupOrphan){0};
                b->nup_unready = b->nup_retirable = false;
                b->nup_verify_failed = b->nup_rebuildable = false;
                if (!b->nup_back_requested) nup_prepare_begin(b, NUP_CHECK);
            } else if (!rebuilding) {
                b->nup_unready = iz_layered_incomplete_preparation(b->nup_target);
                b->nup_retirable = b->nup_unready && iz_layered_recoverable_nup(
                    b->nup_source, b->nup_target, b->nup_entry.title_id);
                if (!b->nup_unready && !b->nup_retained[0]) {
                    b->nup_orphan = (IzNupOrphan){0};
                    iz_layered_nup_orphan(b->nup_target, &b->nup_orphan);
                }
            }
        } else if (start) {
            if (!b->nup_message[0]) {
                b->nup_running = true;
                appletSetAutoSleepDisabled(true);
                if (b->nup_cancel_requested) iz_layered_cancel();
            } else if (b->nup_verifying) {
                b->nup_verifying = false;
            } else b->nup_ready = !b->nup_unready;
        } else if (!start) {
            if (b->nup_checked_target[0])
                snprintf(b->nup_target, sizeof b->nup_target, "%s", b->nup_checked_target);
            const bool after_prepare = b->nup_after_prepare;
            b->nup_after_prepare = false;
            b->nup_ready = !b->nup_message[0] && !b->nup_host_unavailable;
            b->nup_check_retry = b->nup_host_unavailable;
            b->nup_success = after_prepare && b->nup_existing;
            if (b->nup_success) {
                b->transfer_refresh = true;
                snprintf(b->nup_message, sizeof b->nup_message, "Prepared LayeredFS folder is ready. The original NUP was kept.");
            }
            if (!b->nup_cancel_requested && !b->nup_ready && !b->nup_existing && !b->nup_unready && b->nup_target[0])
                iz_layered_nup_orphan(b->nup_target, &b->nup_orphan);
            if (!b->nup_back_requested && b->nup_existing && b->nup_intent != NUP_INTENT_MANAGE) {
                nup_prepare_open_layered(b, self, b->nup_intent == NUP_INTENT_MODS);
                return true;
            }
        }
        if (b->nup_back_requested && !b->nup_running) {
            const bool cancelled = b->nup_cancel_requested &&
                (!start || !strcmp(b->nup_message, "NUP check cancelled."));
            if (cancelled || !b->nup_message[0] || b->nup_existing) b->dialog = b->nup_parent;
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
            if (b->nup_verifying) {
                b->nup_verifying = false;
                b->nup_rebuildable = iz_layered_romfs_blocked(b->nup_target);
                b->nup_verify_failed = progress.romfs_mismatch || b->nup_rebuildable;
                if (b->nup_verify_failed) b->nup_success = b->nup_existing = false;
                snprintf(b->nup_message, sizeof b->nup_message, "%s", progress.error[0] ?
                         progress.error : "The prepared RomFS matches the original NUP.");
                if (b->nup_back_requested && progress.cancelled) b->dialog = b->nup_parent;
                b->nup_back_requested = b->nup_cancel_requested = false;
                return true;
            }
            if (!progress.error[0]) {
                if (b->nup_back_requested) b->dialog = b->nup_parent;
                else {
                    b->nup_after_prepare = true;
                    nup_prepare_begin(b, NUP_CHECK);
                }
                b->nup_back_requested = b->nup_cancel_requested = false;
                return true;
            }
            b->nup_success = b->nup_existing = false;
            b->nup_unready = iz_layered_incomplete_preparation(b->nup_target);
            b->nup_retirable = b->nup_unready && iz_layered_recoverable_nup(
                b->nup_source, b->nup_target, b->nup_entry.title_id);
            snprintf(b->nup_message, sizeof b->nup_message, "%s", progress.error);
            bool clean_cancel = false;
            if (!b->nup_unready) {
                const bool checked = iz_layered_nup_orphan(b->nup_target, &b->nup_orphan);
                clean_cancel = progress.cancelled && checked && !b->nup_orphan.present;
                if (progress.cancelled && !checked)
                    snprintf(b->nup_message, sizeof b->nup_message,
                             "Preparation cancelled. Could not check for unfinished files beside %s.", b->nup_target);
            }
            if (b->nup_back_requested && clean_cancel) b->dialog = b->nup_parent;
            b->nup_back_requested = b->nup_cancel_requested = false;
        }
        return changed || (keys & HidNpadButton_B) != 0;
    }
    if (b->nup_rebuild_confirm) {
        if (keys & HidNpadButton_B) b->nup_rebuild_confirm = false;
        else if (keys & HidNpadButton_A) {
            b->nup_rebuild_confirm = false;
            nup_prepare_begin(b, NUP_REBUILD);
        } else return false;
        return true;
    }
    if (keys & HidNpadButton_B) { b->dialog = b->nup_parent; return true; }
    if ((keys & HidNpadButton_Y) && b->nup_intent == NUP_INTENT_PLAY && b->nup_source[0] &&
        (b->nup_entry.title_id >> 56 != 1 || b->nup_entry.switch2_edition)) {
        nup_play_direct_once(b, self);
        return true;
    }
    if ((keys & HidNpadButton_A) && b->nup_check_retry) {
        nup_prepare_begin(b, NUP_CHECK);
        return true;
    }
    if ((keys & HidNpadButton_A) && b->nup_rebuildable) {
        b->nup_rebuild_confirm = true;
        return true;
    }
    if ((keys & HidNpadButton_X) && (b->nup_verify_failed || b->nup_rebuildable || b->nup_unready ||
                                    b->nup_orphan.present || b->nup_retained[0])) {
        const char *inspect = b->nup_retained[0] ? b->nup_retained :
                              b->nup_verify_failed || b->nup_rebuildable || b->nup_unready ? b->nup_target : b->nup_orphan.path;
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
    if (b->nup_unready && b->nup_retirable && (keys & (HidNpadButton_A | HidNpadButton_ZR))) {
        b->nup_ready = b->nup_back_requested = b->nup_cancel_requested = false;
        nup_prepare_begin(b, (keys & HidNpadButton_A) ? NUP_START : NUP_RETIRE);
        return true;
    }
    if (b->nup_success || b->nup_existing) {
        if (keys & HidNpadButton_ZR) {
            nup_prepare_begin(b, NUP_VERIFY);
            return true;
        }
        if (!b->nup_verify_failed && (keys & (HidNpadButton_A | HidNpadButton_Y))) {
            nup_prepare_open_layered(b, self, (keys & HidNpadButton_Y) != 0);
            return true;
        }
    }
    if ((keys & HidNpadButton_A) && b->nup_ready) {
        b->nup_ready = false;
        b->nup_cancel_requested = b->nup_back_requested = false;
        nup_prepare_begin(b, NUP_START);
        return true;
    }
    return false;
}


static void open_nup_play(Browser *b, const char *self) {
    // Direct for Switch 1 archives uses a separate reader which cannot consume NUP.
    const bool classic = b->options_game.title_id >> 56 == 1 && !b->options_game.switch2_edition;
    b->nup_layered_default = classic;
    b->nup_custom = false;
    b->nup_play_error = !classic &&
        !iz_read_nup_launch(self, b->options_game.title_id, &b->nup_layered_default,&b->nup_custom);
    b->nup_play_cursor = classic ? NUP_PLAY_SETTINGS : NUP_PLAY_DEFAULT;
    b->dialog = DIALOG_NUP_PLAY;
}

static bool update_nup_play(Browser *b, const char *self, u64 keys) {
    const bool classic = b->options_game.title_id >> 56 == 1 && !b->options_game.switch2_edition;
    if (keys & HidNpadButton_B) b->dialog = DIALOG_OPTIONS;
    else if (keys & grid_up) {
        if (b->nup_play_cursor <= (classic ? NUP_PLAY_SETTINGS : NUP_PLAY_DEFAULT)) return false;
        --b->nup_play_cursor;
    } else if (keys & grid_down) {
        if (b->nup_play_cursor + 1 == NUP_PLAY_COUNT) return false;
        ++b->nup_play_cursor;
    } else if ((keys & HidNpadButton_A) || (keys==HidNpadButton_Y &&
               b->nup_play_cursor==NUP_PLAY_DEFAULT && b->nup_custom && !b->nup_play_error)) {
        const Entry *game = &b->options_game;
        switch (b->nup_play_cursor) {
            case NUP_PLAY_DEFAULT: {
                if (classic) return false;
                bool current,custom;
                if (!iz_read_nup_launch(self, game->title_id, &current,&custom)) {
                    b->nup_play_error = true;
                } else if (b->nup_play_error || current!=b->nup_layered_default || custom!=b->nup_custom) {
                    // A retry or a changed preference only refreshes the displayed choice.
                    b->nup_layered_default = current;
                    b->nup_custom=custom;
                    b->nup_play_error = false;
                } else {
                    const bool written=keys==HidNpadButton_Y ? iz_reset_nup_launch(self,game->title_id) :
                        iz_set_game_layered_launch(self,game->title_id,!current);
                    b->nup_play_error=!written || !iz_read_nup_launch(self,game->title_id,&b->nup_layered_default,&b->nup_custom);
                }
                break;
            }
            case NUP_PLAY_SETTINGS: open_nup_prepare(b, NUP_INTENT_SETTINGS); break;
            case NUP_PLAY_PREPARED: open_nup_prepare(b, NUP_INTENT_MANAGE); break;
        }
    } else return false;
    return true;
}
