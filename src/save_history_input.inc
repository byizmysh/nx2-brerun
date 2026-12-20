static bool poll_history_reader(Browser *b, const char *self);

static void clear_history_page(Browser *b) {
    b->history_cursor = b->history_profile = b->history_target = 0;
    b->history_confirmable = 0;
    invalidate_history_read(&b->history_reader);
    b->history_details = b->history_loading = b->history_menu = b->history_policy = false;
    b->history_message[0] = 0;
    iz_save_profiles_free(&b->history_profiles);
    b->history_list_loading = b->history_list_failed = false;
}

// After a verified user mutation, refresh immediately so its status and
// selection refer to the entry just created, renamed or restored.
static void history_refresh(Browser *b, const char *self) {
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
    size_t count;
    clear_history_page(b);
    iz_save_history_free(&b->history);
    if (!iz_save_history_roots(self, b->options_game.title_id, b->options_game.switch1, roots, &count) ||
        !iz_save_history_list(roots, count, b->history_slot, &b->history))
        strcpy(b->history_message, "Could not read the save folders on the SD card.");
}

static void history_select_path(Browser *b, const char *path) {
    for (size_t i = 0; i < b->history.count; ++i) {
        char candidate[IZ_HISTORY_PATH];
        if (iz_save_history_path(&b->history, i, candidate) && !strcmp(candidate, path)) {
            b->history_cursor = i;
            return;
        }
    }
}

static bool history_same_session(const Browser *b) {
    return b->layered_recovery_tools && b->layered.data[0] &&
        b->layered.nsz == b->options_game.switch1 &&
        iz_layered_donor_is_self(b->layered.id, b->options_game.title_id);
}

static bool history_pinned_own(const IzLayeredSession *l) {
    return l->preview.pinned_launch_nonce && l->preview.self && !l->preview.sdsaves && l->settings.self &&
        l->settings.method != IZ_LAYERED_DIRECT && iz_layered_donor_is_self(l->preview.donor, l->id);
}

static IzSaveHistoryGame history_game(const Browser *b) {
    IzSaveHistoryGame game = {.title = b->options_game.title_id, .host = b->host_program_id,
                              .switch1 = b->options_game.switch1, .route = b->history_route};
    const IzLayeredSession *l = &b->layered;
    if (game.route.attempt && (!history_same_session(b) || !history_pinned_own(l) ||
        game.route.nonce != l->preview.pinned_launch_nonce || game.route.attempt != l->attempt ||
        game.route.title != l->id || game.route.mode != l->settings.mode || strcmp(game.route.data, l->data)))
        game.route.nonce = 0;
    return game;
}

static bool read_history_list(HistoryReader *r) {
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
    size_t count;
    const char *self = r->default_app ? NULL : r->path;
    if (!iz_save_history_roots(self, r->game.title, r->game.switch1, roots, &count) ||
        !count || !history_read_current(r)) return false;
    r->active = iz_save_history_active_slot(self, roots[0], r->game);
    if (!r->slot) r->slot = ((r->active ? r->active - 1 : 0) + r->shift) % 9 + 1;
    return iz_save_history_list_checked(roots, count, r->slot, &r->history, history_read_current, r);
}

static void request_history_list(Browser *b, const char *self) {
    clear_history_page(b);
    b->history_list_loading = true;
    poll_history_reader(b, self);
}

static void open_save_history_at(Browser *b, const char *self, unsigned slot) {
    b->history_route = (IzSaveHistoryRoute){0};
    const IzLayeredSession *l = &b->layered;
    const bool recovery = l->screen == IZ_LFS_GAME_ERROR || l->screen == IZ_LFS_DONOR_ERROR ||
        l->screen == IZ_LFS_CONFIRM_ROUTE;
    if (recovery && history_same_session(b) && l->attempt && history_pinned_own(l)) {
        b->history_route = (IzSaveHistoryRoute){.attempt = l->attempt, .nonce = l->preview.pinned_launch_nonce,
                                               .title = l->id, .mode = l->settings.mode};
        strcpy(b->history_route.data, l->data);
    }
    b->history_active = b->history_shift = 0;
    b->history_slot = slot <= 9 ? slot : 0;
    b->dialog = DIALOG_SAVE_HISTORY;
    request_history_list(b, self);
}

static void open_save_history(Browser *b, const char *self) {
    open_save_history_at(b, self, 0);
}

static void move_history_slot(Browser *b, const char *self, u64 keys) {
    const unsigned step = keys & HidNpadButton_R ? 1 : 8;
    if (b->history_slot) b->history_slot = (b->history_slot - 1 + step) % 9 + 1;
    else b->history_shift = (b->history_shift + step) % 9;
    request_history_list(b, self);
}

static bool history_writable(Browser *b) {
    if (!lfs_in_place() && !lfs_language_pending()) return true;
    strcpy(b->history_message, "Finish recovering the previous LayeredFS session first.");
    return false;
}

static bool history_job_in_background(HistoryAction job) {
    return job == HISTORY_SNAPSHOT || job == HISTORY_RESTORE || job == HISTORY_EXPORT ||
           job == HISTORY_CONFIRM_SNAPSHOT;
}

static void history_restore_targets(Browser *b, const char *self) {
    if (!history_writable(b)) return;
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH], source[IZ_HISTORY_PATH];
    size_t count;
    if (!iz_save_history_path(&b->history, b->history_cursor, source) ||
        !iz_save_history_roots(self, b->options_game.title_id, b->options_game.switch1, roots, &count) ||
        !iz_save_free_slots(roots, count, &b->history_available)) {
        strcpy(b->history_message, "Could not check the destination slots.");
        return;
    }
    if (!b->history.items[b->history_cursor].name[0]) {
        unsigned reserved;
        if (!iz_save_slot_committed(source)) {
            b->history_available = 0;
            strcpy(b->history_message, "Confirm the source slot write before copying.");
            return;
        }
        if (!iz_switch1_reserved_slots(self, b->options_game.title_id, &reserved)) {
            b->history_available = 0;
            strcpy(b->history_message, "Could not check the other save folders.");
            return;
        }
        b->history_available &= ~reserved;
        if (b->history_active <= 9) b->history_available &= ~(1u << b->history_active);
    }
    b->history_confirmable = iz_save_restore_confirmable(source, roots[0]);
    b->history_available |= b->history_confirmable;
    if (!b->history_available) {
        strcpy(b->history_message, "All nine slots are already in use.");
        return;
    }
    const unsigned first = b->history_confirmable ? b->history_confirmable : b->history_available;
    b->history_target = 1;
    while (!(first & (1u << b->history_target))) ++b->history_target;
    b->history_message[0] = 0;
}

static void history_run_job(Browser *b, const char *self) {
    HistoryAction job = b->history_job;
    b->history_job = HISTORY_NO_ACTION;
    if (!history_writable(b)) return;
    char path[IZ_HISTORY_PATH], result[IZ_HISTORY_PATH], attempt[32];
    if (!iz_save_history_path(&b->history, b->history_cursor, path)) {
        strcpy(b->history_message, "The selected save is unavailable.");
        return;
    }
    if (job == HISTORY_CONFIRM_SNAPSHOT) {
        const IzSaveGeneration *item = &b->history.items[b->history_cursor];
        const IzSaveBackupResult status = iz_confirm_layered_snapshot(b->history.slots[item->source], item->name);
        b->history_menu = false;
        if (status == IZ_SAVE_BACKUP_DONE) {
            history_refresh(b, self);
            history_select_path(b, path);
        }
        const char *message = status == IZ_SAVE_BACKUP_DONE ? "Snapshot write confirmed." :
            status == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED ? "Snapshot is visible. Card write unconfirmed." :
            status == IZ_SAVE_BACKUP_INVALID_SNAPSHOT ? "Could not verify the snapshot against its saved proof or original slot." :
            "Could not confirm the snapshot write. Check the SD card.";
        strcpy(b->history_message, ui_label(message));
        return;
    }
    if (job == HISTORY_PIN || job == HISTORY_UNPIN) {
        const bool pin = job == HISTORY_PIN;
        if (!iz_save_history_set_pin(path, pin)) {
            strcpy(b->history_message, "Could not change snapshot protection.");
            return;
        }
        b->history.items[b->history_cursor].pinned = pin;
        b->history_menu = false;
        strcpy(b->history_message, pin ? "Snapshot pinned." : "Snapshot unpinned.");
        return;
    }
    if (job == HISTORY_RENAME) {
        char label[64] = {0};
        const IzSaveGeneration *item = &b->history.items[b->history_cursor];
        if (!history_keyboard(item->label, label)) { b->history_message[0] = 0; return; }
        if (!iz_save_history_label(path, label)) { strcpy(b->history_message, "Could not save this name."); return; }
        size_t selected = b->history_cursor;
        history_refresh(b, self);
        if (selected < b->history.count) b->history_cursor = selected;
        strcpy(b->history_message, "Name saved.");
        return;
    }
    if (job == HISTORY_ACTIVATE) {
        char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH], target[IZ_HISTORY_PATH];
        size_t count;
        const unsigned slot = b->history_slot;
        IzSaveSelection selected = IZ_SAVE_SELECTION_FAILED;
        if (iz_save_history_roots(self, b->options_game.title_id, b->options_game.switch1, roots, &count) &&
            iz_layered_slot_path(roots[0], slot, target, sizeof target) == IZ_SLOT_PRESENT && !strcmp(target, path))
            selected = iz_save_history_activate(self, roots[0], history_game(b), slot);
        if (selected == IZ_SAVE_SELECTION_FAILED) {
            strcpy(b->history_message, "Could not set the active save slot.");
            return;
        }
        // The recovery shortcut returns to an already open LayeredFS session.
        IzLayeredSession *l = &b->layered;
        if (history_same_session(b) && !strcmp(l->data, roots[0])) {
            if (selected == IZ_SAVE_SELECTION_SELF) l->settings.self_slot = slot;
            else if (selected == IZ_SAVE_SELECTION_PROFILE) l->profile_slot = (int)slot;
            else {
                l->settings.slot = slot;
                if (iz_layered_switch2_session(l)) {
                    l->settings.slot_selected = true;
                    l->automatic_slot_from = 0;
                }
                l->profile_slot = 0;
            }
            l->preview_ready = false;
            l->fallback_donor = 0;
        }
        b->history_active = slot;
        history_refresh(b, self);
        const char *message = selected == IZ_SAVE_SELECTION_SELF ?
            "Slot %u selected for launches using its installed copy." :
            "Slot %u selected for this game's next LayeredFS launch.";
        snprintf(b->history_message, sizeof b->history_message, ui_label(message), slot);
        return;
    }
    bool enough = false;
    const bool space_checked = iz_save_history_has_space(path, path, &enough);
    if (job != HISTORY_RESTORE && (!space_checked || !enough)) {
        strcpy(b->history_message, "Check the SD card's available space and that the save is readable.");
        return;
    }
    if (job == HISTORY_EXPORT) {
        const IzSaveBackupResult status = iz_save_history_export(path, b->options_game.title_id, b->history_slot, result);
        if (status == IZ_SAVE_BACKUP_DONE || status == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED) {
            b->history_menu = false;
            const char *message = status == IZ_SAVE_BACKUP_DONE ? "Verified export to %.120s" :
                                  "Export visible at %.110s. Card write unconfirmed.";
            snprintf(b->history_message, sizeof b->history_message, ui_label(message), result + 5);
        } else strcpy(b->history_message, ui_label(status == IZ_SAVE_BACKUP_EMPTY ?
                      "This slot has no profile save files to copy." : "Export failed. Check free space and the SD card."));
        return;
    }
    if (job == HISTORY_RESTORE) {
        char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH], leaf[20];
        char retry_name[IZ_RESTORE_NAME_SIZE] = {0};
        unsigned free_slots;
        size_t count;
        const unsigned target = b->history_target;
        b->history_target = 0;
        if (!b->history.items[b->history_cursor].name[0] && !iz_save_slot_committed(path)) {
            strcpy(b->history_message, "The source slot write is unconfirmed.");
            return;
        }
        if (target >= 1 && target <= 9 && (b->history_confirmable & (1u << target))) {
            IzSaveBackupResult status = IZ_SAVE_BACKUP_ERROR;
            if (iz_save_history_roots(self, b->options_game.title_id, b->options_game.switch1, roots, &count))
                status = iz_confirm_save_restore(path, roots[0], target);
            if (status == IZ_SAVE_BACKUP_DONE) {
                b->history_slot = target;
                history_refresh(b, self);
            }
            b->history_menu = false;
            const char *message = status == IZ_SAVE_BACKUP_DONE ? "Card write confirmed for slot %u." :
                                  status == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED ? "Slot %u is visible. Card write unconfirmed." :
                                  "Could not verify the restored copy in slot %u.";
            snprintf(b->history_message, sizeof b->history_message, ui_label(message), target);
            return;
        }
        unsigned reserved = 0;
        if (target < 1 || target > 9 ||
            (!b->history.items[b->history_cursor].name[0] &&
             (!iz_switch1_reserved_slots(self,b->options_game.title_id,&reserved) ||
              target == b->history_active || (reserved & (1u << target)))) ||
            !iz_save_history_roots(self, b->options_game.title_id, b->options_game.switch1, roots, &count) ||
            !iz_save_free_slots(roots, count, &free_slots) || !(free_slots & (1u << target))) {
            strcpy(b->history_message, "The destination is no longer free. Choose another slot.");
            return;
        }
        snprintf(leaf, sizeof leaf, "slot-%u", target);
        IzSaveBackupResult restored = IZ_SAVE_BACKUP_ERROR;
        const bool may_copy = space_checked && enough;
        if (!may_copy || !mkdir(roots[0], 0777) || errno == EEXIST)
            restored = iz_copy_save_accounts_new(path, roots[0], leaf, may_copy, retry_name);
        if (restored == IZ_SAVE_BACKUP_INVALID_SNAPSHOT) {
            strcpy(b->history_message, ui_label("Session snapshot failed verification."));
            return;
        }
        if (restored != IZ_SAVE_BACKUP_DONE && restored != IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED) {
            if (retry_name[0]) {
                snprintf(b->history_message, sizeof b->history_message,
                         ui_label("Prepared copy %s. Retry its snapshot for slot %u."), retry_name, target);
                return;
            }
            for (size_t i = 0; i < count; ++i) {
                IzSaveRestoreWork work;
                if (!iz_save_restore_scan(roots[i], target, &work) || !work.slot) continue;
                snprintf(b->history_message, sizeof b->history_message,
                         ui_label("Restore stopped. Check %s for slot %u on a PC."), work.name, work.slot);
                return;
            }
            strcpy(b->history_message, "Restore failed. Check free space and the SD card.");
            return;
        }
        if (restored == IZ_SAVE_BACKUP_DONE) {
            b->history_slot = target;
            history_refresh(b, self);
        }
        b->history_menu = false;
        const char *message = restored == IZ_SAVE_BACKUP_DONE ? "Verified copy restored to slot %u." :
            "Slot %u is visible. Card write unconfirmed.";
        snprintf(b->history_message, sizeof b->history_message, ui_label(message), target);
        return;
    }
    if (job != HISTORY_SNAPSHOT) return;
    snprintf(attempt, sizeof attempt, "manual-%016llx", (unsigned long long)time(NULL));
    IzSaveBackupResult status = iz_snapshot_layered_saves(path, attempt, result, sizeof result);
    history_refresh(b, self);
    if (status == IZ_SAVE_BACKUP_DONE || status == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED) {
        history_select_path(b, result);
        if (status == IZ_SAVE_BACKUP_DONE) strcpy(b->history_message, "Snapshot created and verified.");
        else {
            const char *leaf = strrchr(result, '/');
            snprintf(b->history_message, sizeof b->history_message,
                     ui_label("Snapshot %.64s is visible. Card write unconfirmed."), leaf ? leaf + 1 : result);
        }
    } else strcpy(b->history_message, status == IZ_SAVE_BACKUP_EMPTY ?
                  "This slot contains no saved profile files." : "Snapshot failed. Check free space and the SD card.");
}

static bool poll_history_reader(Browser *b, const char *self) {
    HistoryReader *r = &b->history_reader;
    if (r->busy) {
        if (!atomic_load_explicit(&r->done, memory_order_acquire)) return false;
        r->busy = false;
        if (b->history_list_loading && r->list && history_read_current(r)) {
            b->history_list_loading = false;
            b->history_list_failed = !r->ok;
            if (r->ok) {
                // Transfer only the old allocation back to the reader for cleanup.
                IzSaveGeneration *previous = b->history.items;
                b->history = r->history;
                r->history.items = previous;
                r->history.count = r->history.sources = 0;
                b->history_active = r->active;
                b->history_slot = r->slot;
                b->history_shift = 0;
            }
            return true;
        }
        if (b->history_loading && !r->list && history_read_current(r)) {
            b->history_loading = false;
            if (r->ok) {
                b->history_profiles = r->profiles;
                r->profiles = (IzSaveProfiles){0};
            } else {
                b->history_details = false;
                strcpy(b->history_message, ui_label("Could not read the profiles in this save."));
            }
            return true;
        }
    }
    if (!b->history_loading && !b->history_list_loading) return false;
    bool ok = start_history_reader(r);
    r->list = b->history_list_loading;
    if (r->list) {
        r->default_app = !self;
        if (self && strlen(self) >= sizeof r->path) ok = false;
        if (self && ok) strcpy(r->path, self);
        r->game = history_game(b);
        r->slot = b->history_slot;
        r->shift = b->history_shift;
    } else if (ok) ok = iz_save_history_path(&b->history, b->history_cursor, r->path);
    if (!ok) {
        b->history_list_failed = r->list;
        b->history_details = b->history_loading = b->history_list_loading = false;
        if (!r->list) strcpy(b->history_message, ui_label("Could not read the profiles in this save."));
        return true;
    }
    r->reading = atomic_load_explicit(&r->generation, memory_order_acquire);
    r->busy = true;
    atomic_store_explicit(&r->done, false, memory_order_relaxed);
    ueventSignal(&r->wake);
    return false;
}

static bool update_save_history(Browser *b, const char *self, u64 keys) {
    if (b->history_job != HISTORY_NO_ACTION) {
        if (history_job_in_background(b->history_job)) {
            invalidate_history_read(&b->history_reader);
            start_layered_work(b, self, LAYERED_HISTORY_SAVE);
        } else history_run_job(b, self);
        return true;
    }
    if (b->history_details && (keys & HidNpadButton_B)) {
        invalidate_history_read(&b->history_reader);
        iz_save_profiles_free(&b->history_profiles);
        b->history_loading = b->history_details = false;
        b->history_message[0] = 0;
        return true;
    }
    if (b->history_list_loading || b->history_list_failed) {
        if (keys & HidNpadButton_B) {
            clear_history_page(b);
            iz_save_history_free(&b->history);
            b->dialog = DIALOG_SWITCH_SAVES;
            return true;
        }
        if (keys & (HidNpadButton_L | HidNpadButton_R)) {
            move_history_slot(b, self, keys);
            return true;
        }
        if (b->history_list_failed && (keys & HidNpadButton_A)) {
            request_history_list(b, self);
            return true;
        }
        return poll_history_reader(b, self);
    }
    const bool reader_changed = poll_history_reader(b, self);
    if (!keys) return reader_changed;
    if (b->history_policy) {
        if (keys & HidNpadButton_B) b->history_policy = false;
        else if ((keys & grid_up) && b->history_keep) --b->history_keep;
        else if ((keys & grid_down) && b->history_keep < 2) ++b->history_keep;
        else if ((keys & HidNpadButton_A) && history_writable(b)) {
            const char *slot = b->history.slots[b->history.items[b->history_cursor].source];
            if (iz_save_set_retention(slot, b->history_keep * 5)) {
                b->history_policy = b->history_menu = false;
                strcpy(b->history_message, "Snapshot retention saved for this slot.");
            } else strcpy(b->history_message, "Could not save this slot's retention policy.");
        }
        return true;
    }
    if (b->history_target) {
        if (keys & HidNpadButton_B) b->history_target = 0;
        else if (keys & (grid_up | grid_down)) {
            do {
                b->history_target = keys & grid_down ? b->history_target % 9 + 1 : (b->history_target + 7) % 9 + 1;
            } while (!(b->history_available & (1u << b->history_target)));
        } else if (keys & HidNpadButton_A) {
            b->history_job = HISTORY_RESTORE;
            strcpy(b->history_message, ui_label(b->history_confirmable & (1u << b->history_target) ?
                   "Verifying the restored copy..." : "Restoring and verifying all profiles..."));
        }
        return true;
    }
    if (b->history_menu) {
        HistoryAction rows[HISTORY_ACTION_COUNT];
        size_t n = history_actions(&b->history, b->history_cursor, rows);
        if (keys & HidNpadButton_B) b->history_menu = false;
        else if ((keys & grid_up) && b->history_action) --b->history_action;
        else if ((keys & grid_down) && b->history_action + 1 < n) ++b->history_action;
        else if ((keys & HidNpadButton_A) && b->history_action < n) {
            HistoryAction action = rows[b->history_action];
            if (!history_job_in_background(action) && !history_writable(b)) return true;
            if (action == HISTORY_RETENTION) {
                const char *slot = b->history.slots[b->history.items[b->history_cursor].source];
                b->history_policy = true;
                b->history_keep = iz_save_retention(slot) / 5;
                b->history_message[0] = 0;
                return true;
            }
            if (action == HISTORY_RESTORE || action == HISTORY_DUPLICATE) {
                invalidate_history_read(&b->history_reader);
                start_layered_work(b, self, LAYERED_HISTORY_TARGETS);
                return true;
            }
            b->history_job = action;
            strcpy(b->history_message, action == HISTORY_ACTIVATE ? "Saving slot selection..." :
                   action == HISTORY_RENAME ? "Opening keyboard..." :
                   action == HISTORY_CONFIRM_SNAPSHOT ? "Verifying the snapshot..." : "Copying and verifying saved data...");
        }
        return true;
    }
    if (!b->history_details && (keys & HidNpadButton_Y)) {
        HistoryAction rows[HISTORY_ACTION_COUNT];
        if (history_actions(&b->history, b->history_cursor, rows)) {
            b->history_menu = true;
            b->history_action = 0;
            b->history_message[0] = 0;
        }
        return true;
    }
    const size_t count = b->history_details ? b->history_profiles.count : b->history.count;
    size_t *cursor = b->history_details ? &b->history_profile : &b->history_cursor;
    if (keys & HidNpadButton_B) {
        b->history_message[0] = 0;
        iz_save_history_free(&b->history);
        b->dialog = DIALOG_SWITCH_SAVES;
    } else if ((keys & grid_up) && *cursor) --*cursor;
    else if ((keys & grid_down) && *cursor + 1 < count) ++*cursor;
    else if (!b->history_details && (keys & (HidNpadButton_L | HidNpadButton_R))) {
        move_history_slot(b, self, keys);
    } else if (!b->history_details && count && (keys & HidNpadButton_A)) {
        b->history_profile = 0;
        b->history_message[0] = 0;
        b->history_details = b->history_loading = true;
        poll_history_reader(b, self);
    }
    return true;
}
