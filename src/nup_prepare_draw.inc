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
                 "A: preserve incomplete folder and retry  ·  X: inspect files" :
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
        } else if (b->nup_intent == NUP_INTENT_PLAY && b->nup_message[0]) {
            wrapped_title(524, 669, "Playing once with Direct loader uses its own save slot and skips installed LayeredFS mods.",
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
    game_menu_page("Play options", display_name(&b->options_game), MENU_ICON_ROCKET);
    const bool layered = b->nup_layered_default;
    const char *names[NUP_PLAY_COUNT] = {
        "Play once with Direct loader", "Play once with LayeredFS",
        layered ? "Use Direct loader for this game" : "Use LayeredFS for this game",
        "LayeredFS settings", "Prepared copy",
    };
    const char *details[NUP_PLAY_COUNT] = {
        "Play the original NUP", "Play using a prepared folder on microSD",
        b->nup_play_error ? "Could not read or save the launch method" :
        layered ? "Current default: LayeredFS" : "Current default: Direct loader",
        "Choose a donor and check its startup user requirements",
        "Check, verify or rebuild the LayeredFS files",
    };
    static const IzMenuIcon icons[NUP_PLAY_COUNT] = {
        MENU_ICON_ROCKET, MENU_ICON_PACKAGE_OPEN, MENU_ICON_SETTINGS_2, MENU_ICON_GAMEPAD_2, MENU_ICON_FILE_SEARCH,
    };
    for (unsigned i = 0; i < NUP_PLAY_COUNT; ++i)
        game_menu_icon_row(GAME_MENU_BODY_Y + i * GAME_MENU_ROW_STEP, names[i], details[i],
                           i == b->nup_play_cursor, false, icons[i]);
    wrapped_title(524, 742, "Each launch method uses its own saved data. RomFS mods apply to LayeredFS.",
                  FOOTER_TEXT, 872);
    if (b->options_game.nup_addons == NUP_ADDONS_PRESENT)
        text(524, 814, "DLC from the NUP is available through Direct loader.", MUTED, PANEL, FOOTER_TEXT, 872);
}
