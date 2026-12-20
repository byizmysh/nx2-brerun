static void history_date(time_t when, char out[32]) {
    struct tm utc;
    if (!when || !gmtime_r(&when, &utc) || !strftime(out, 32, "%Y-%m-%d %H:%M UTC", &utc))
        strcpy(out, "Date unavailable");
}

static void draw_save_history(const Browser *b) {
    char heading[96], line[160];
    snprintf(heading, sizeof heading, "LayeredFS  ·  Slot %u%s", b->history_slot,
             b->history_slot == b->history_active ? "  (active)" : "");
    game_menu_page(b->history_slot ? heading : "Save history", b->save_title, MENU_ICON_SAVE);
    if (b->history_list_loading || b->history_list_failed) {
        text(524, 278, ui_label(b->history_list_failed ? "Could not read save history. Press A to retry." :
                               "Reading save history…"), MUTED, PANEL, BODY_TEXT, 872);
        return;
    }
    if (b->history_policy) {
        const char *labels[] = {"Keep every snapshot", "Keep at least 5 automatic snapshots", "Keep at least 10 automatic snapshots"};
        for (size_t i = 0; i < 3; ++i)
            game_menu_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * i, ui_label(labels[i]), i ? "Trim older exact duplicates after a verified automatic copy" :
                          "Default / automatic cleanup disabled", b->history_keep == i, false);
        text(524, 458, "Unique, pinned, named and manual snapshots are always kept.", MUTED, PANEL, FOOTER_TEXT, 872);
        if (b->history_message[0]) text(524, 814, b->history_message, GOLD, PANEL, FOOTER_TEXT, 872);
        return;
    }
    if (b->history_target) {
        const bool confirming = b->history_confirmable & (1u << b->history_target);
        text(524, 236, ui_label(confirming ? "Confirm a restored copy" :
             b->history_cursor < b->history.count && !b->history.items[b->history_cursor].name[0] ?
             "Duplicate to an unused slot" : "Restore a copy to an unused slot"),
             TEXT, PANEL, BODY_TEXT, 872);
        snprintf(line, sizeof line, ui_label(confirming ? "Confirm write to slot %u" : "Slot %u"), b->history_target);
        game_menu_row(312, line, ui_label(confirming ? "Verify the current copy and confirm the card write." :
                      "D-pad to choose a destination. The current active slot is kept."), true, false);
        if (b->history_message[0]) text(524, 814, b->history_message, GOLD, PANEL, FOOTER_TEXT, 872);
        return;
    }
    if (b->history_menu) {
        HistoryAction rows[HISTORY_ACTION_COUNT];
        size_t n = history_actions(&b->history, b->history_cursor, rows);
        for (size_t i = 0; i < n; ++i)
            game_menu_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * i, ui_label(history_action_name[rows[i]]), ui_label(history_action_detail[rows[i]]),
                          i == b->history_action, false);
        if (b->history_message[0]) text(524, 814, b->history_message, GOLD, PANEL, FOOTER_TEXT, 872);
        return;
    }
    if (b->history_loading) {
        text(524, 278, ui_label("Reading saved profiles…"), MUTED, PANEL, BODY_TEXT, 872);
        return;
    }
    size_t cursor = b->history_details ? b->history_profile : b->history_cursor;
    size_t count = b->history_details ? b->history_profiles.count : b->history.count;
    size_t first = cursor / SWITCH_SAVE_PAGE * SWITCH_SAVE_PAGE;
    if (!count) text(524, 278, b->history_details ? ui_label("No saved profiles in this slot.") :
                     b->history.retired_folder ? "No usable snapshots in this slot." :
                     ui_label("No saved data or snapshots in this slot."), MUTED, PANEL, BODY_TEXT, 872);
    for (size_t i = first; i < count && i < first + SWITCH_SAVE_PAGE; ++i) {
        char label[96], date[32];
        if (b->history_details) {
            const IzSaveProfile *p = &b->history_profiles.items[i];
            if (!strcmp(p->uid, "device")) snprintf(label, sizeof label, "Device save (shared by all users)");
            else snprintf(label, sizeof label, "%s  %s", p->nickname[0] ? p->nickname : "Profile", p->uid);
            history_date(p->modified, date);
            snprintf(line, sizeof line, "%llu files / %llu bytes / %s", (unsigned long long)p->files,
                     (unsigned long long)p->bytes, date);
        } else {
            const IzSaveGeneration *g = &b->history.items[i];
            history_date(g->created, date);
            snprintf(label, sizeof label, "%s%s", g->name[0] ? (!strncmp(g->name, "manual-", 7) ? "Manual snapshot  " : "Snapshot  ") : ui_label("Current files"),
                     g->name[0] ? date : "");
            if (g->unconfirmed) snprintf(label, sizeof label, "%s", ui_label("Snapshot write unconfirmed"));
            else if (g->label[0]) snprintf(label, sizeof label, "%s", g->label);
            snprintf(line, sizeof line, "LayeredFS  /  %s%s%s%s%s", g->pinned ? "Pinned / " : "", g->label[0] && g->name[0] ? date : "",
                     g->label[0] && g->name[0] ? " / " : "", g->source ? "Earlier folder / " : "",
                     g->name[0] ? g->name : b->history.slots[g->source]);
        }
        game_menu_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * (i - first), label, line, cursor == i, false);
    }
    if (!b->history_details && b->history.retired_folder) {
        snprintf(line, sizeof line, "Cleanup incomplete. Keep backups/slot-%u/.retired-*", b->history_slot);
        text(524, count ? 753 : 334, line, GOLD, PANEL, FOOTER_TEXT, 720);
    }
    if (count) {
        snprintf(line, sizeof line, "%zu / %zu", cursor + 1, count);
        text(1396 - text_width(line, FOOTER_TEXT), 753, line, MUTED, PANEL, FOOTER_TEXT, 872);
    }
    if (b->history_message[0]) text(524, 814, b->history_message, GOLD, PANEL, FOOTER_TEXT, 872);
}
