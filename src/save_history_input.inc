static void history_refresh(Browser *b, const char *self) {
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
    size_t count;
    b->history_cursor = b->history_profile = 0;
    b->history_details = false;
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
    if (iz_save_history_roots(self, b->options_game.title_id, b->options_game.switch1, roots, &count) &&
        iz_layered_settings_read(roots[0], &cfg)) return cfg.slot;
    return iz_load_library_settings().save_slot;
}

static void open_save_history(Browser *b, const char *self) {
    b->history_slot = b->history_active = history_active_slot(b, self);
    history_refresh(b, self);
    b->dialog = DIALOG_SAVE_HISTORY;
}

static bool update_save_history(Browser *b, const char *self, u64 keys) {
    if (!keys) return false;
    const size_t count = b->history_details ? b->history_profiles.count : b->history.count;
    size_t *cursor = b->history_details ? &b->history_profile : &b->history_cursor;
    if (keys & HidNpadButton_B) {
        b->history_message[0] = 0;
        if (b->history_details) {
            iz_save_profiles_free(&b->history_profiles);
            b->history_details = false;
        } else {
            iz_save_history_free(&b->history);
            b->dialog = DIALOG_SWITCH_SAVES;
        }
    } else if ((keys & grid_up) && *cursor) --*cursor;
    else if ((keys & grid_down) && *cursor + 1 < count) ++*cursor;
    else if (!b->history_details && (keys & (HidNpadButton_L | HidNpadButton_R))) {
        b->history_slot = keys & HidNpadButton_R ? b->history_slot % 9 + 1 : (b->history_slot + 7) % 9 + 1;
        history_refresh(b, self);
    } else if (!b->history_details && count && (keys & HidNpadButton_A)) {
        char path[IZ_HISTORY_PATH];
        b->history_profile = 0;
        b->history_message[0] = 0;
        if (iz_save_history_path(&b->history, *cursor, path) && iz_save_history_profiles(path, &b->history_profiles))
            b->history_details = true;
        else strcpy(b->history_message, "Could not read the profiles in this save.");
    }
    return true;
}
