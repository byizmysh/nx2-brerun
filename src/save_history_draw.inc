static void history_date(time_t when, char out[32]) {
    struct tm utc;
    if (!when || !gmtime_r(&when, &utc) || !strftime(out, 32, "%Y-%m-%d %H:%M UTC", &utc))
        strcpy(out, "Date unavailable");
}

static void history_message_draw(const Browser *b) {
    if (b->history_message[0])
        menu_message(GAME_MENU_X,GAME_MENU_BODY_Y+(SWITCH_SAVE_PAGE+1)*GAME_MENU_ROW_STEP+GAME_MENU_SECTION_GAP,
                     GAME_MENU_WIDTH,2,b->history_message,GOLD);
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
        game_menu_context("Automatic snapshot retention", TEAL, NULL);
        const char *labels[] = {"Keep every snapshot", "Keep at least 5 automatic snapshots", "Keep at least 10 automatic snapshots"};
        for (size_t i = 0; i < 3; ++i)
            game_menu_icon_row_with_action(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * i, ui_label(labels[i]), i ? "Trim older exact duplicates after a verified automatic copy" :
                          "Default / automatic cleanup disabled", b->history_keep == i, false, MENU_ICON_COPY, false);
        text(524, 458, "Unique, pinned, named and manual snapshots are always kept.", MUTED, PANEL, FOOTER_TEXT, 872);
        history_message_draw(b);
        return;
    }
    if (b->history_target) {
        const bool confirming = b->history_confirmable & (1u << b->history_target);
        game_menu_context(ui_label(confirming ? "Confirm a restored copy" :
             b->history_cursor < b->history.count && !b->history.items[b->history_cursor].name[0] ?
             "Duplicate to an unused slot" : "Restore a copy to an unused slot"),
             TEAL, NULL);
        snprintf(line, sizeof line, ui_label(confirming ? "Confirm write to slot %u" : "Slot %u"), b->history_target);
        game_menu_icon_row_with_action(GAME_MENU_BODY_Y, line, ui_label(confirming ? "Verify the current copy and confirm the card write." :
                      "D-pad to choose a destination. The current active slot is kept."), true, false, MENU_ICON_SAVE, false);
        history_message_draw(b);
        return;
    }
    if (b->history_menu) {
        game_menu_context("Save actions", TEAL, NULL);
        static const IzMenuIcon icons[HISTORY_ACTION_COUNT] = {
            [HISTORY_SNAPSHOT]=MENU_ICON_SAVE, [HISTORY_RESTORE]=MENU_ICON_ROTATE_CCW,
            [HISTORY_ACTIVATE]=MENU_ICON_GAMEPAD_2, [HISTORY_RENAME]=MENU_ICON_SETTINGS_2,
            [HISTORY_EXPORT]=MENU_ICON_DOWNLOAD, [HISTORY_PIN]=MENU_ICON_SAVE,
            [HISTORY_UNPIN]=MENU_ICON_SAVE, [HISTORY_RETENTION]=MENU_ICON_SETTINGS_2,
            [HISTORY_CONFIRM_SNAPSHOT]=MENU_ICON_LIST_CHECKS, [HISTORY_DUPLICATE]=MENU_ICON_COPY
        };
        HistoryAction rows[HISTORY_ACTION_COUNT];
        size_t n = history_actions(&b->history, b->history_cursor, rows);
        for (size_t i = 0; i < n; ++i)
            game_menu_icon_row_with_action(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * i, ui_label(history_action_name[rows[i]]), ui_label(history_action_detail[rows[i]]),
                          i == b->history_action, false, icons[rows[i]], false);
        history_message_draw(b);
        return;
    }
    if (b->history_loading) {
        text(524, 278, ui_label("Reading saved profiles…"), MUTED, PANEL, BODY_TEXT, 872);
        return;
    }
    size_t cursor = b->history_details ? b->history_profile : b->history_cursor;
    size_t count = b->history_details ? b->history_profiles.count : b->history.count;
    size_t first = cursor / SWITCH_SAVE_PAGE * SWITCH_SAVE_PAGE;
    menu_page_track(first,SWITCH_SAVE_PAGE,count);
    if (count) snprintf(line, sizeof line, "%zu / %zu", cursor + 1, count);
    game_menu_context(b->history_details ? "Saved profiles" : "Save history", TEAL, count ? line : NULL);
    if (!count) text(524, 278, b->history_details ? ui_label("No saved profiles in this slot.") :
                     b->history.retired_folder ? "No usable snapshots in this slot." :
                     ui_label("No saved data or snapshots in this slot."), MUTED, PANEL, BODY_TEXT, 872);
    for (size_t i = first; i < count && i < first + SWITCH_SAVE_PAGE; ++i) {
#ifdef BR_POINTER_UI
        br_bind(&hit_map,GAME_MENU_X,GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * (i - first),
                GAME_MENU_WIDTH,GAME_MENU_ROW_HEIGHT,BR_HIT_ROW,i);
#endif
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
        game_menu_icon_row_with_action(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * (i - first), label, line,
                                       cursor == i, false, b->history_details ? MENU_ICON_USER_ROUND : MENU_ICON_SAVE, false);
    }
    if (!b->history_details && b->history.retired_folder) {
        snprintf(line, sizeof line, "Cleanup incomplete. Keep backups/slot-%u/.retired-*", b->history_slot);
        text(GAME_MENU_X, count ? GAME_MENU_BODY_Y+SWITCH_SAVE_PAGE*GAME_MENU_ROW_STEP+GAME_MENU_SECTION_GAP :
             GAME_MENU_BODY_Y+GAME_MENU_ROW_STEP+GAME_MENU_SECTION_GAP, line, GOLD, PANEL, FOOTER_TEXT, GAME_MENU_WIDTH);
    }
    history_message_draw(b);
}
