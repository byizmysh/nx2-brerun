static void draw_nup_prepare(const Browser *b) {
    game_menu_page(b->nup_intent == NUP_INTENT_MODS ? "Prepare for Mods" :
                   b->nup_intent == NUP_INTENT_SETTINGS ? "LayeredFS settings" :
                   b->nup_intent == NUP_INTENT_MANAGE ? "Prepared copy" : "Play with LayeredFS",
                   display_name(&b->nup_entry), MENU_ICON_PACKAGE_OPEN);
    text(524, 248, ui_label("Original NUP on microSD"), MUTED, PANEL, FOOTER_TEXT, 872);
    wrapped_title(524, 276, b->nup_source, FOOTER_TEXT, 872);
    text(524, 339, ui_label("Separate prepared folder"), MUTED, PANEL, FOOTER_TEXT, 872);
    wrapped_title(524, 367, b->nup_target, FOOTER_TEXT, 872);
    if (b->nup_rebuild_confirm) {
        wrapped_title(524, 536, ui_label("Keep the damaged copy in a recovery folder and rebuild from the original NUP?"),
                      BODY_TEXT, 872);
        return;
    }
    if (!b->nup_checking && b->nup_needed) {
        char needed[40], free[40], detail[128];
        bytes_label(needed, sizeof needed, b->nup_needed);
        if (b->nup_free_known) {
            bytes_label(free, sizeof free, b->nup_free);
            snprintf(detail, sizeof detail, "%s %s  ·  %s %s", ui_label("Needed"), needed,
                     ui_label("Available"), free);
        } else snprintf(detail, sizeof detail, "%s %s", ui_label("Needed"), needed);
        text(524, 444, detail, TEXT, PANEL, BODY_TEXT, 872);
    }
    if (b->nup_checking || b->nup_starting || b->nup_retiring) {
        text(524, 546, ui_label(b->nup_retiring ? "Preserving unfinished NUP files…" :
             b->nup_verifying ? "Opening the original NUP and prepared RomFS…" :
             "Checking NUP and free space…"), TEAL, PANEL, BODY_TEXT, 872);
        if (b->nup_back_requested)
            text(524, 600, ui_label("Returning when the check finishes"), GOLD, PANEL, FOOTER_TEXT, 872);
    } else if (b->nup_running) {
        text(524, 534, ui_label(b->nup_progress.stage), TEAL, PANEL, BODY_TEXT, 872);
        if (b->nup_progress.total) {
            const uint64_t done = b->nup_progress.done < b->nup_progress.total ?
                b->nup_progress.done : b->nup_progress.total;
            rect(524, 602, 872, 9, CONTROL);
            rect(524, 602, (int)(872.0 * done / b->nup_progress.total), 9, TEAL);
            char copied[40], total[40], line[96];
            bytes_label(copied, sizeof copied, done);
            bytes_label(total, sizeof total, b->nup_progress.total);
            snprintf(line, sizeof line, "%s / %s", copied, total);
            text(524, 632, line, MUTED, PANEL, FOOTER_TEXT, 872);
        }
        if (b->nup_cancel_requested)
            text(524, 691, ui_label("Stopping after the current block"), GOLD, PANEL, FOOTER_TEXT, 872);
    } else {
        if (b->nup_message[0])
            wrapped_title(524, 536, ui_label(b->nup_message), BODY_TEXT, 872);
        else if (b->nup_ready)
            text(524, 546, ui_label(b->nup_intent == NUP_INTENT_PLAY ?
                 "Prepare the files and continue to LayeredFS launch." :
                 b->nup_intent == NUP_INTENT_MODS ? "Prepare this game once to open its LayeredFS mods." :
                 b->nup_intent == NUP_INTENT_SETTINGS ? "Prepare this game once to configure its donor." :
                 "Prepare the separate LayeredFS folder."), TEAL,
                 PANEL, BODY_TEXT, 872);
        if (b->nup_unready) {
            text(524, 678, ui_label(b->nup_retirable ?
                 "Verify first to reuse the files. Retry keeps a separate copy." :
                 "X: inspect files. This folder needs manual review."),
                 GOLD, PANEL, FOOTER_TEXT, 872);
        } else if (b->nup_orphan.present && !b->nup_retained[0]) {
            char bytes[40], detail[128];
            bytes_label(bytes, sizeof bytes, b->nup_orphan.bytes);
            snprintf(detail, sizeof detail, "%s · %s %s", ui_label(b->nup_orphan.verified ?
                     "Verified unfinished work" : "Unverified temporary files"),
                     ui_label("Files"), bytes);
            text(524, 651, detail, GOLD, PANEL, FOOTER_TEXT, 872);
            wrapped_title(524, 680, b->nup_orphan.path, FOOTER_TEXT, 872);
            text(524, 766, ui_label(b->nup_orphan.verified && b->nup_orphan.count == 1 ?
                 "A: preserve this work and retry  ·  X: inspect files" :
                 "Inspect these files before any manual cleanup."), MUTED,
                 PANEL, FOOTER_TEXT, 872);
        } else if (b->nup_intent == NUP_INTENT_PLAY && b->nup_message[0] &&
                   (b->nup_entry.title_id >> 56 != 1 || b->nup_entry.switch2_edition)) {
            wrapped_title(524, 669, "Playing once with Direct loader uses its own save slot and the same RomFS mods.",
                          FOOTER_TEXT, 872);
        } else {
            text(524, 681, ui_label("The original NUP stays on microSD."), MUTED,
                 PANEL, FOOTER_TEXT, 872);
        }
    }
    if (b->nup_retained[0]) {
        text(524, 733, ui_label("Unfinished work preserved at:"), GOLD, PANEL, FOOTER_TEXT, 872);
        wrapped_title(524, 762, b->nup_retained, FOOTER_TEXT, 872);
    }
}

static void draw_nup_play(const Browser *b) {
    game_menu_page("Launch settings", display_name(&b->options_game), MENU_ICON_ROCKET);
    const bool layered = b->nup_layered_default;
    const bool classic = b->options_game.title_id >> 56 == 1 && !b->options_game.switch2_edition;
    int y = menu_section(GAME_MENU_CONTEXT_Y, "LIBRARY");
    if (classic)
        menu_row_status(y, "Launch mode", "Switch 1 NUP uses a prepared copy on microSD.",
                        false, false, MENU_ICON_ROCKET, false, "LayeredFS", TEAL);
    else menu_row_status(y, "Default mode", b->nup_play_error ? "Could not read or save the launch mode. A to retry." :
        b->nup_custom ? (layered ? "This game  ·  Prepared copy" : "This game  ·  Original NUP") :
        (layered ? "Global  ·  Prepared copy" : "Global  ·  Original NUP"),
        b->nup_play_cursor == NUP_PLAY_DEFAULT, false, MENU_ICON_ROCKET, false,
        b->nup_play_error ? "Retry" : layered ? "LayeredFS" : "Direct",
        b->nup_play_error || layered ? GOLD : TEAL);
    y = menu_section(y+GAME_MENU_ROW_STEP+GAME_MENU_GROUP_GAP, "LAYEREDFS");
    experimental_row(y,"LayeredFS settings","Choose a donor and compatibility options",
                     b->nup_play_cursor == NUP_PLAY_SETTINGS,MENU_ICON_GAMEPAD_2);
    y += GAME_MENU_ROW_STEP;
    game_menu_icon_row(y,"Prepared copy","Verify or rebuild the files on microSD",
                       b->nup_play_cursor == NUP_PLAY_PREPARED,false,MENU_ICON_FILE_SEARCH);
    y += GAME_MENU_ROW_STEP+GAME_MENU_SECTION_GAP;
    text(524,y,classic ? "The original NUP is kept after preparation." :
         "The two modes share mods and keep separate saves.",MUTED,PANEL,FOOTER_TEXT,872);
    if (!classic && b->quick_layered)
        text(524,y+36,"In the library, ZL tries the other mode once.",TEAL,PANEL,FOOTER_TEXT,872);
    if (b->options_game.nup_addons == NUP_ADDONS_PRESENT)
        text(524,y+80,"LayeredFS needs prepared DLC and Service stand-in.",MUTED,PANEL,FOOTER_TEXT,872);
}
