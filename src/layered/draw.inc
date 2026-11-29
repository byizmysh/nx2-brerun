static void layered_text(int y, const char *message, unsigned ink) {
    const int x = 524, width = 872;
    for (unsigned row = 0; row < 7 && *message && y < 922; ++row, y += 36) {
        char line[256];
        size_t n = 0, space = 0;
        while (message[n] && message[n] != '\n' && n + 1 < sizeof(line)) {
            line[n] = message[n];
            line[n + 1] = 0;
            if (text_width(line, FOOTER_TEXT) > width) break;
            if (message[n] == ' ') space = n;
            ++n;
        }
        if (!n) break;
        if (message[n] && message[n] != '\n' && space) n = space;
        line[n] = 0;
        text(x, y, line, ink, PANEL, FOOTER_TEXT, width);
        message += n;
        while (*message == ' ' || *message == '\n') ++message;
    }
}

static void draw_layered(const Browser *b) {
    const IzLayeredSession *l = &b->layered;
    const int x = 524, width = 872;
    rounded_panel(464, 73, 992, 878, 24, PANEL, 0x111a2a);
    text(x, 100, "Launch settings", TEXT, PANEL, TITLE_TEXT, width);
    text(x, 172, l->name, MUTED, PANEL, BODY_TEXT, width);
    if (l->screen == IZ_LFS_DUPLICATES) {
        char detail[112];
        snprintf(detail, sizeof(detail), "%zu original NUP(s) with a matching prepared version · %zu marked",
                 b->duplicate_count, b->duplicate_marked);
        text(x, 237, "Library duplicates", TEAL, PANEL, BODY_TEXT, width);
        layered_text(287, detail, TEXT);
        const size_t first = b->duplicate_cursor / 7 * 7;
        for (size_t i = first; i < b->duplicate_count && i < first + 7; ++i) {
            const Duplicate d = b->duplicates[i];
            const Entry *entry = &b->items[d.entry];
            char label[192];
            snprintf(label, sizeof(label), "%s%s", d.marked ? "Marked · " : "", display_name(entry));
            game_menu_row(333 + 64 * (i - first), label, entry->name, b->duplicate_cursor == i, d.marked);
        }
        layered_text(807, "Verify that the extracted game works before deleting its original NUP. The extracted copy excludes DLC.", MUTED);
        return;
    }
    if (l->screen == IZ_LFS_CONFIRM_DUPLICATES || l->screen == IZ_LFS_DELETE_DUPLICATES) {
        char detail[192];
        snprintf(detail, sizeof(detail), "Delete %zu marked original NUP(s) and their parts? The extracted folders and save data stay on the card.",
                 b->duplicate_marked);
        text(x, 248, "Delete marked NUP files?", DELETE_TEXT, PANEL, TITLE_TEXT, width);
        layered_text(330, detail, TEXT);
        layered_text(490, l->screen == IZ_LFS_CONFIRM_DUPLICATES ? "Press A to review the deletion." :
                     "Press X to permanently delete the marked files, or B to go back.", DELETE_TEXT);
        return;
    }
    if (l->screen == IZ_LFS_DEFAULTS) {
        const char *const methods[] = {"Automatic", "Direct loader", "LayeredFS"};
        text(x, 237, "Library defaults", TEAL, PANEL, BODY_TEXT, width);
        game_menu_row(295, "Launch method", methods[l->defaults.method], l->cursor == 0, false);
        game_menu_row(360, "Whole RomFS", l->defaults.whole ? "On" : "Off", l->cursor == 1, false);
        layered_text(455, "Defaults apply to games without saved launch settings. X saves the defaults.", MUTED);
        return;
    }
    if (l->screen == IZ_LFS_CHOOSE_DONOR) {
        static const char *const choices[] = {"Automatic", "Current title", "Random compatible title"};
        text(x, 224, "Select an installed game as the donor", TEAL, PANEL, BODY_TEXT, width);
        int first = l->cursor / 9 * 9;
        for (int i = first; i < l->donor_count + IZ_DONOR_TITLE && i < first + 9; ++i) {
            char id[24];
            const bool automatic = i < IZ_DONOR_TITLE;
            if (!automatic) snprintf(id, sizeof(id), "%016llx", (unsigned long long)l->donors[i - IZ_DONOR_TITLE]);
            game_menu_row(280 + 64 * (i - first), automatic ? choices[i] : l->donor_names[i - IZ_DONOR_TITLE],
                          automatic ? "Choose this donor mode" : id, l->cursor == i, false);
        }
        if (!l->folder[0]) layered_text(550, "Unpack the game to see all compatible installed titles.", MUTED);
        return;
    }
    if (l->screen == IZ_LFS_CHOOSE_ARCHIVE) {
        text(x, 224, "Select a game from this archive", TEAL, PANEL, BODY_TEXT, width);
        const int first = l->cursor / 9 * 9;
        for (int i = first; i < l->archive_count && i < first + 9; ++i) {
            char id[48];
            snprintf(id, sizeof(id), "%016llx", (unsigned long long)l->choices[i].title);
            game_menu_row(280 + 64 * (i - first), l->choices[i].name[0] ? l->choices[i].name : id, id, l->cursor == i, false);
        }
        return;
    }
    if (l->screen != IZ_LFS_SETTINGS) {
        const char *title = "LayeredFS";
        unsigned color = TEAL;
        switch (l->screen) {
            case IZ_LFS_EXTRACT: title = "Unpack this game?"; break;
            case IZ_LFS_EXTRACTING: title = "Unpacking on the SD card"; break;
            case IZ_LFS_CONFIRM_SAVE: title = "Check the donor's saved data"; color = GOLD; break;
            case IZ_LFS_CONFIRM_BITS: title = "Donor's bitness could not be verified"; color = GOLD; break;
            case IZ_LFS_CONFIRM_SERVICES: title = "The donor lacks some services"; color = GOLD; break;
            case IZ_LFS_ENLARGE: title = "Enlarge the system save?"; color = DELETE_TEXT; break;
            case IZ_LFS_START: title = "Preparing LayeredFS"; break;
            case IZ_LFS_REMOVE_SOURCE: title = "Keep the original NUP?"; break;
            case IZ_LFS_CONFIRM_IMPORT: title = "Copy the direct-loader save?"; break;
            default: break;
        }
        text(x, 248, title, color, PANEL, TITLE_TEXT, width);
        if (l->screen == IZ_LFS_EXTRACT) {
            char size[40], line[152];
            bytes_label(size, sizeof(size), l->unpack_bytes);
            snprintf(line, sizeof(line), "Estimated additional SD space: %s", size);
            if (l->unpack_bytes) text(x, 325, line, TEXT, PANEL, BODY_TEXT, width);
            layered_text(394, l->nup ?
                "LayeredFS needs the game's ExeFS and RomFS on the card. Added content is not kept in the extracted folder. You can keep the original NUP for direct launch." :
                "This archive is unpacked once. The original file stays on the card.", MUTED);
        } else if (l->screen == IZ_LFS_EXTRACTING) {
            text(x, 328, l->extraction.stage, MUTED, PANEL, BODY_TEXT, width);
            if (l->extraction.total) {
                uint64_t done = l->extraction.done < l->extraction.total ? l->extraction.done : l->extraction.total;
                rect(x, 400, width, 9, CONTROL);
                rect(x, 400, (int)((double)width * done / l->extraction.total), 9, TEAL);
            }
        } else if (l->screen == IZ_LFS_ENLARGE) {
            layered_text(330, "The donor's system save allocation will be enlarged after making a backup. This change cannot be reversed through BreRun.", ALERT_INK);
        } else if (l->screen == IZ_LFS_REMOVE_SOURCE) {
            layered_text(330, "Extraction is complete. A keeps the original. Press X if you want to delete the original NUP and launch from the extracted folder.", MUTED);
        } else if (l->screen == IZ_LFS_CONFIRM_IMPORT) {
            layered_text(330, "Copy the direct-loader save into the selected LayeredFS slot for every user on the console. The direct-loader save stays where it is. The destination slot must be unused.", MUTED);
        } else if (l->screen == IZ_LFS_START) {
            text(x, 328, "Preparing the game and backing up the donor's saves…", MUTED, PANEL, BODY_TEXT, width);
        } else layered_text(330, l->message, color == GOLD ? GOLD : TEXT);
        return;
    }

    text(x, 217, iz_layered_kind(l), TEAL, PANEL, FOOTER_TEXT, width);
    const bool active = l->support.usable && l->settings.method != IZ_LAYERED_DIRECT;
    const char *donor_modes[] = {"Automatic", "Current title", "Random compatible title", "Choose an installed title"};
    const char *start_modes[] = {"Automatic", "Direct loader", "LayeredFS"};
    char slot[96], system_save[96], donor[256];
    snprintf(slot, sizeof(slot), "Slot %u", l->settings.slot);
    if (l->settings.self_slot) snprintf(system_save, sizeof(system_save), "Use slot %u", l->settings.self_slot);
    else snprintf(system_save, sizeof(system_save), "Use the console's saves when launching over itself");
    if (!l->support.usable)
        snprintf(donor, sizeof(donor), "LayeredFS unavailable · A for details");
    else if (!active)
        snprintf(donor, sizeof(donor), "Requires the LayeredFS launch method");
    else if (!l->folder[0])
        snprintf(donor, sizeof(donor), "%s", l->nup || l->archive ? "A to prepare game" : "Game files required · A for details");
    else if (l->preview.name[0])
        snprintf(donor, sizeof(donor), "%s: %.*s", donor_modes[l->settings.mode], 170, l->preview.name);
    else if (l->settings.mode == IZ_DONOR_TITLE && l->settings.donor)
        snprintf(donor, sizeof(donor), "%s: %016llx", donor_modes[l->settings.mode], (unsigned long long)l->settings.donor);
    else snprintf(donor, sizeof(donor), "%s", donor_modes[l->settings.mode]);
    const char *const labels[IZ_LAYERED_ROWS] = {"Launch method", "Donor", "Save slot", "Allow its installed copy",
        "Saves when using its installed copy", "Whole RomFS", "Show this screen before launch", "Name-filter SDK", "Copy direct-loader save", "Start"};
    const char *const values[IZ_LAYERED_ROWS] = {start_modes[l->settings.method], donor, slot,
        l->settings.self ? "On" : "Off", system_save,
        l->settings.whole ? "On (requires a compatible kaiHEN fork)" : "Off",
        l->settings.ask ? "On" : "Off", l->settings.ngc ? "On, if the game's folder has ngc-sdk.nso" : "Off", "Copy to an unused LayeredFS slot",
        active ? (l->folder[0] ? "Start through LayeredFS" : "Prepare the game for LayeredFS") :
            (l->direct ? "Start with the direct loader" : "LayeredFS is required")};
    const int y = 248;
    for (int i = 0; i < IZ_LAYERED_ROWS; ++i)
        game_menu_row(y + i * 58, labels[i], values[i], l->cursor == i, false);

    const char *warning = !l->support.usable ? l->support.why :
        !active ? NULL : l->preview.why[0] ? l->preview.why :
        l->preview.card_out ? "The donor's game card is not inserted." :
        l->preview.bits_unknown ? "The donor's 32-bit compatibility could not be verified." :
        l->preview.services[0] ? "The donor may deny services used by this game." :
        l->preview.small ? "The donor's save may be too small. Check it before launch." :
        l->preview.self && !l->settings.self_slot ? "The system saves of this game will be used." :
        l->folder[0] ? "The donor's existing saves are backed up and restored after play." : NULL;
    if (warning && *warning) layered_text(837, warning, GOLD);
}
