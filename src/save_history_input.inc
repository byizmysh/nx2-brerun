static void history_refresh(Browser *b, const char *self) {
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
    size_t count;
    b->history_cursor = b->history_profile = b->history_target = 0;
    invalidate_profile_read(&b->history_reader);
    b->history_details = b->history_loading = b->history_menu = b->history_policy = false;
    b->history_message[0] = 0;
    iz_save_profiles_free(&b->history_profiles);
    iz_save_history_free(&b->history);
    if (!iz_save_history_roots(self, b->options_game.title_id, b->options_game.switch1, roots, &count) ||
        !iz_save_history_list(roots, count, b->history_slot, &b->history))
        strcpy(b->history_message, "Could not read the save folders on the SD card.");
}

static unsigned history_active_slot(const Browser *b, const char *self) {
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
    size_t count;
    IzLayeredSettings cfg;
    if (!iz_save_history_roots(self, b->options_game.title_id, b->options_game.switch1, roots, &count) || !count)
        return 0;
    int binding = iz_modsets_binding(roots[0]);
    if (binding < 0) return 0;
    if (binding > 0) return (unsigned)binding;
    if (iz_layered_settings_read(roots[0], &cfg)) return cfg.slot;
    return iz_load_library_settings().save_slot;
}

static void open_save_history(Browser *b, const char *self) {
    b->history_active = history_active_slot(b, self);
    b->history_slot = b->history_active ? b->history_active : 1;
    history_refresh(b, self);
    b->dialog = DIALOG_SAVE_HISTORY;
}

static bool history_writable(Browser *b) {
    if (!lfs_in_place() && !lfs_language_pending()) return true;
    strcpy(b->history_message, "Finish recovering the previous LayeredFS session first.");
    return false;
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
        struct stat st;
        if (!iz_save_history_roots(self, b->options_game.title_id, b->options_game.switch1, roots, &count) ||
            snprintf(target, sizeof target, "%s/save-lfs-%u", roots[0], b->history_slot) >= (int)sizeof target ||
            strcmp(target, path) || lstat(path, &st) || !S_ISDIR(st.st_mode) ||
            !iz_save_history_activate(self, roots[0], b->options_game.switch1, b->history_slot)) {
            strcpy(b->history_message, "Could not set the active save slot.");
            return;
        }
        b->history_active = b->history_slot;
        history_refresh(b, self);
        snprintf(b->history_message, sizeof b->history_message, "Slot %u selected for this game's next LayeredFS launch.", b->history_slot);
        return;
    }
    bool enough = false;
    if (!iz_save_history_has_space(path, path, &enough) || !enough) {
        strcpy(b->history_message, "Check the SD card's available space and that the save is readable.");
        return;
    }
    if (job == HISTORY_EXPORT) {
        if (iz_save_history_export(path, b->options_game.title_id, b->history_slot, result)) {
            b->history_menu = false;
            snprintf(b->history_message, sizeof b->history_message, "Verified export to %.142s", result + 5);
        } else strcpy(b->history_message, "Export failed. Check free space and the SD card.");
        return;
    }
    if (job == HISTORY_RESTORE) {
        char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH], leaf[20];
        unsigned free_slots;
        size_t count;
        unsigned target = b->history_target;
        if (target < 1 || target > 9 ||
            !iz_save_history_roots(self, b->options_game.title_id, b->options_game.switch1, roots, &count) ||
            !iz_save_free_slots(roots, count, &free_slots) || !(free_slots & (1u << target))) {
            b->history_target = 0;
            strcpy(b->history_message, "The destination is no longer free. Choose another slot.");
            return;
        }
        snprintf(leaf, sizeof leaf, "save-lfs-%u", target);
        if ((mkdir(roots[0], 0777) && errno != EEXIST) ||
            iz_copy_save_accounts_new(path, roots[0], leaf) != IZ_SAVE_BACKUP_DONE) {
            b->history_target = 0;
            strcpy(b->history_message, "Restore failed. Check free space and the SD card.");
            return;
        }
        b->history_slot = target;
        history_refresh(b, self);
        snprintf(b->history_message, sizeof b->history_message, "Verified copy restored to slot %u.", target);
        return;
    }
    if (job != HISTORY_SNAPSHOT) return;
    snprintf(attempt, sizeof attempt, "manual-%016llx", (unsigned long long)time(NULL));
    IzSaveBackupResult status = iz_snapshot_layered_saves(path, attempt, result, sizeof result);
    history_refresh(b, self);
    if (status == IZ_SAVE_BACKUP_DONE) {
        for (size_t i = 0; i < b->history.count; ++i) {
            if (iz_save_history_path(&b->history, i, path) && !strcmp(path, result)) { b->history_cursor = i; break; }
        }
        strcpy(b->history_message, "Snapshot created and verified.");
    } else strcpy(b->history_message, status == IZ_SAVE_BACKUP_EMPTY ?
                  "This slot contains no saved profile files." : "Snapshot failed. Check free space and the SD card.");
}

static bool poll_history_profiles(Browser *b) {
    SaveProfileReader *r = &b->history_reader;
    if (r->busy) {
        if (!atomic_load_explicit(&r->done, memory_order_acquire)) return false;
        r->busy = false;
        if (b->history_loading && profile_read_current(r)) {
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
    if (!b->history_loading) return false;
    if (!start_profile_reader(r) || !iz_save_history_path(&b->history, b->history_cursor, r->path)) {
        b->history_details = b->history_loading = false;
        strcpy(b->history_message, ui_label("Could not read the profiles in this save."));
        return true;
    }
    r->reading = atomic_load_explicit(&r->generation, memory_order_acquire);
    r->busy = true;
    atomic_store_explicit(&r->done, false, memory_order_relaxed);
    ueventSignal(&r->wake);
    return false;
}

static bool update_save_history(Browser *b, const char *self, u64 keys) {
    if (b->history_job != HISTORY_NO_ACTION) { history_run_job(b, self); return true; }
    if (b->history_details && (keys & HidNpadButton_B)) {
        invalidate_profile_read(&b->history_reader);
        iz_save_profiles_free(&b->history_profiles);
        b->history_loading = b->history_details = false;
        b->history_message[0] = 0;
        return true;
    }
    const bool profiles_changed = poll_history_profiles(b);
    if (!keys) return profiles_changed;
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
        } else if ((keys & HidNpadButton_A) && history_writable(b)) {
            b->history_job = HISTORY_RESTORE;
            strcpy(b->history_message, "Restoring and verifying all profiles...");
        }
        return true;
    }
    if (b->history_menu) {
        HistoryAction rows[HISTORY_ACTION_COUNT];
        size_t n = history_actions(&b->history, b->history_cursor, rows);
        if (keys & HidNpadButton_B) b->history_menu = false;
        else if ((keys & grid_up) && b->history_action) --b->history_action;
        else if ((keys & grid_down) && b->history_action + 1 < n) ++b->history_action;
        else if ((keys & HidNpadButton_A) && b->history_action < n && history_writable(b)) {
            HistoryAction action = rows[b->history_action];
            if (action == HISTORY_RETENTION) {
                const char *slot = b->history.slots[b->history.items[b->history_cursor].source];
                b->history_policy = true;
                b->history_keep = iz_save_retention(slot) / 5;
                b->history_message[0] = 0;
                return true;
            }
            if (action == HISTORY_RESTORE) {
                char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
                size_t count;
                if (!iz_save_history_roots(self, b->options_game.title_id, b->options_game.switch1, roots, &count) ||
                    !iz_save_free_slots(roots, count, &b->history_available)) {
                    strcpy(b->history_message, "Could not check the destination slots.");
                } else if (!b->history_available) strcpy(b->history_message, "All nine slots are already in use.");
                else {
                    b->history_target = 1;
                    while (!(b->history_available & (1u << b->history_target))) ++b->history_target;
                    b->history_message[0] = 0;
                }
                return true;
            }
            b->history_job = action;
            strcpy(b->history_message, action == HISTORY_ACTIVATE ? "Saving slot selection..." :
                   action == HISTORY_RENAME ? "Opening keyboard..." : "Copying and verifying saved data...");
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
        b->history_slot = keys & HidNpadButton_R ? b->history_slot % 9 + 1 : (b->history_slot + 7) % 9 + 1;
        history_refresh(b, self);
    } else if (!b->history_details && count && (keys & HidNpadButton_A)) {
        b->history_profile = 0;
        b->history_message[0] = 0;
        b->history_details = b->history_loading = true;
        poll_history_profiles(b);
    }
    return true;
}
