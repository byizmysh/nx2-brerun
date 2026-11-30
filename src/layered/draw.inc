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

static const char *const layered_actions[] = {
    [LAYERED_RESTORE] = "Restoring the previous donor",
    [LAYERED_OPEN] = "Opening LayeredFS",
    [LAYERED_DONORS] = "Reading installed donors",
    [LAYERED_PREVIEW] = "Checking donor compatibility and saves",
    [LAYERED_LAUNCH] = "Preparing the donor for launch",
    [LAYERED_SAVE_SWITCH_SETTINGS] = "Saving game settings",
};

static void draw_layered_wait(const LayeredWork *work) {
    rounded_panel(464, 251, 992, 285, 24, PANEL, 0x111a2a);
    text(524, 300, layered_actions[work->action], TEXT, PANEL, TITLE_TEXT, 872);
    char elapsed[64];
    snprintf(elapsed, sizeof elapsed, "Elapsed time %u s", work->seconds);
    text(524, 399, elapsed, TEAL, PANEL, BODY_TEXT, 872);
}

static const char *layered_donor_name(const IzLayeredSession *l, char identifier[24]) {
    if (l->preview.name[0]) return l->preview.name;
    if (l->settings.mode != IZ_DONOR_TITLE || !l->settings.donor) return "Automatic selection";
    for (int i = 0; i < l->donor_count; ++i)
        if (l->donors[i] == l->settings.donor) return l->donor_names[i];
    snprintf(identifier, 24, "%016llx", (unsigned long long)l->settings.donor);
    return identifier;
}

static void draw_layered_space(const IzLayeredSession *l, int y) {
    const uint64_t usable = l->free_bytes + (l->replace_previous ? l->previous_copy.bytes : 0);
    const bool shortage = l->free_known && l->copy_bytes > usable;
    char needed[40], free[40] = "Unavailable", line[194];
    bytes_label(needed, sizeof needed, l->copy_bytes);
    if (l->free_known) bytes_label(free, sizeof free, l->free_bytes);
    snprintf(line, sizeof line, "Needed%s: %s     Free on microSD: %s", l->archive ? " (estimate)" : "", needed, free);
    text(544, y, line, TEXT, PANEL, BODY_TEXT, 824);
    if (l->replace_previous && l->free_known) {
        bytes_label(free, sizeof free, usable);
        snprintf(line, sizeof line, "Estimated free after replacement: %s%s", free, shortage ? " (not enough space)" : "");
        text(544, y + 36, line, shortage ? GOLD : MUTED, PANEL, FOOTER_TEXT, 824);
    } else if (shortage) {
        bytes_label(needed, sizeof needed, l->copy_bytes - usable);
        snprintf(line, sizeof line, "Not enough space. Free at least %s more.", needed);
        text(544, y + 36, line, GOLD, PANEL, FOOTER_TEXT, 824);
    }
}

static void draw_layered(const Browser *b) {
    const IzLayeredSession *l = &b->layered;
    const bool launch = l->nsz && !l->settings_only;
    const int x = 524, width = 872;
    rounded_panel(464, 73, 992, 878, 24, PANEL, 0x111a2a);
    text(x, 100, launch ? "Launch with LayeredFS" : l->nsz ? "LayeredFS settings" : "Launch settings",
         TEXT, PANEL, TITLE_TEXT, width);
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
        const int offset = launch ? 0 : IZ_DONOR_TITLE;
        const int first = l->cursor / 9 * 9;
        text(x, 224, launch ? "Choose a Switch 1 donor" : "Select a donor",
             TEAL, PANEL, BODY_TEXT, width);
        for (int i = first; i < l->donor_count + offset && i < first + 9; ++i) {
            char id[24];
            const bool automatic = i < offset;
            if (!automatic) snprintf(id, sizeof(id), "%016llx", (unsigned long long)l->donors[i - offset]);
            const bool previous = !automatic && l->settings.mode == IZ_DONOR_TITLE && l->donors[i - offset] == l->settings.donor;
            game_menu_row(280 + 64 * (i - first), automatic ? choices[i] : l->donor_names[i - offset],
                          automatic ? "Choose this donor mode" : previous ? "Previously selected donor" : id,
                          l->cursor == i, false);
        }
        if (launch) layered_text(875, "The donor's saves are backed up before launch.", MUTED);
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
    if (l->screen == IZ_LFS_CONFIRM_COPY) {
        char donor_id[24], previous_id[24], size[40], detail[96];
        snprintf(previous_id, sizeof previous_id, "%016llx", (unsigned long long)l->previous_copy.title);
        bytes_label(size, sizeof size, l->previous_copy.bytes);
        snprintf(detail, sizeof detail, "Prepared LayeredFS files on microSD (%s)", size);
        text(x, 242, "Review donor and prepared copy", TEAL, PANEL, BODY_TEXT, width);
        game_menu_row(323, layered_donor_name(l, donor_id), "Donor for this launch", false, false);
        game_menu_row(397, l->previous_copy.name[0] ? l->previous_copy.name : previous_id, detail, false, false);
        draw_layered_space(l, 468);
        game_menu_row(572, "Replace previous copy", "Remove the prepared copy listed above and prepare this game.",
                      l->replace_previous, false);
        game_menu_row(644, "Keep both copies", "Prepare this game alongside the previous copy.",
                      !l->replace_previous, false);
        layered_text(730, "Replacement affects only the prepared files shown above.", MUTED);
        return;
    }
    if (l->screen != IZ_LFS_SETTINGS) {
        const char *title = "LayeredFS";
        unsigned color = TEAL;
        switch (l->screen) {
            case IZ_LFS_EXTRACT: title = l->nsz ? "Prepare game files?" : "Unpack this game?"; break;
            case IZ_LFS_EXTRACTING: title = l->nsz && !l->extraction.total && !l->import_bytes && !l->nsz_cache[0] ?
                "Checking storage" : l->nsz ? "Preparing Switch 1 files" : "Unpacking on the SD card"; break;
            case IZ_LFS_CONFIRM_SAVE: title = "Check the donor's saved data"; color = GOLD; break;
            case IZ_LFS_CONFIRM_BITS: title = "Donor's bitness could not be verified"; color = GOLD; break;
            case IZ_LFS_CONFIRM_SERVICES: title = "The donor lacks some services"; color = GOLD; break;
            case IZ_LFS_ENLARGE: title = "Enlarge the system save?"; color = DELETE_TEXT; break;
            case IZ_LFS_START: title = "Preparing LayeredFS"; break;
            case IZ_LFS_REMOVE_SOURCE: title = "Keep the original NUP?"; break;
            case IZ_LFS_CONFIRM_IMPORT: title = "Copy the direct-loader save?"; break;
            default: break;
        }
        text(x, 248, title, color, PANEL, l->nsz ? BODY_TEXT : TITLE_TEXT, width);
        if (l->screen == IZ_LFS_EXTRACT) {
            int y = 325;
            if (l->nsz) {
                char donor_id[24];
                game_menu_row(y, layered_donor_name(l, donor_id), "Donor for this launch", false, false);
                y += 74;
            }
            draw_layered_space(l, y + 4);
            layered_text(y + 108, l->nsz ?
                !l->nsz_cache[0] ? "First launch imports the game beside its archive. Preparation continues after the import." :
                l->reuse_romfs ? "BreRun will reuse the existing RomFS and prepare the game's ExeFS for the donor." :
                "The import has several RomFS parts. BreRun will join them into one image for LayeredFS." :
                l->nup ?
                "LayeredFS needs the game's ExeFS and RomFS on the card. Added content is not kept in the extracted folder. You can keep the original NUP for direct launch." :
                "This archive is unpacked once. The original file stays on the card.", MUTED);
        } else if (l->screen == IZ_LFS_EXTRACTING) {
            text(x, 328, l->extraction.stage, MUTED, PANEL, BODY_TEXT, width);
            if (l->extraction.total) {
                uint64_t done = l->extraction.done < l->extraction.total ? l->extraction.done : l->extraction.total;
                rect(x, 400, width, 9, CONTROL);
                rect(x, 400, (int)((double)width * done / l->extraction.total), 9, TEAL);
                char estimate[64];
                const unsigned seconds = l->copy_estimate.seconds;
                if (done == l->extraction.total) snprintf(estimate, sizeof estimate, "Finishing…");
                else if (!seconds) snprintf(estimate, sizeof estimate, "Estimating time…");
                else if (seconds >= 3600) snprintf(estimate, sizeof estimate, "About %u h %02u min left", seconds / 3600, (seconds / 60) % 60);
                else if (seconds >= 60) snprintf(estimate, sizeof estimate, "About %u min %02u s left", seconds / 60, seconds % 60);
                else snprintf(estimate, sizeof estimate, "About %u s left", seconds);
                text(x + width - text_width(estimate, FOOTER_TEXT), 429, estimate, MUTED, PANEL, FOOTER_TEXT, width);
            }
        } else if (l->screen == IZ_LFS_CONFIRM_SAVE) {
            char donor_id[24], available[100], needed[100];
            game_menu_row(322, layered_donor_name(l, donor_id), "Donor for this launch", false, false);
            if (l->preview.small) {
                snprintf(available, sizeof available, "%llu KiB for save data / %llu KiB for the journal",
                         (unsigned long long)(l->preview.save >> 10), (unsigned long long)(l->preview.journal >> 10));
                game_menu_row(396, "Donor save allocation", available, false, false);
                if (l->preview.small == 1) {
                    snprintf(needed, sizeof needed, "%llu KiB for save data / %llu KiB for the journal",
                             (unsigned long long)(l->preview.need >> 10), (unsigned long long)(l->preview.need_journal >> 10));
                    game_menu_row(470, "Required by this game", needed, false, false);
                } else layered_text(485, "The required save size is unknown.", GOLD);
                layered_text(555, "LayeredFS temporarily uses the donor's save allocation. BreRun restores the donor when you reopen it.", MUTED);
            } else layered_text(399, l->message, GOLD);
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
    else if (!l->folder[0] && !l->nsz)
        snprintf(donor, sizeof(donor), "%s", l->nup || l->archive ? "A to prepare game" : "Game files required · A for details");
    else if (l->preview.name[0])
        snprintf(donor, sizeof(donor), "%s: %.*s", donor_modes[l->settings.mode], 170, l->preview.name);
    else if (l->settings.mode == IZ_DONOR_TITLE && l->settings.donor)
        snprintf(donor, sizeof(donor), "%s: %016llx", donor_modes[l->settings.mode], (unsigned long long)l->settings.donor);
    else snprintf(donor, sizeof(donor), "%s", donor_modes[l->settings.mode]);
    const char *const labels[IZ_LAYERED_ROWS] = {"Launch method", "Donor", "Save slot", "Allow its installed copy",
        "Saves when using its installed copy", "Whole RomFS", "Show this screen before launch", "Name-filter SDK",
        "Copy direct-loader save", "Keep prepared copy", "Start"};
    const char *const values[IZ_LAYERED_ROWS] = {start_modes[l->settings.method], donor, slot,
        l->settings.self ? "On" : "Off", system_save,
        l->settings.whole ? "On (requires a compatible kaiHEN fork)" : "Off",
        l->nsz ? "Always" : l->settings.ask ? "On" : "Off", l->settings.ngc ? "On, if the game's folder has ngc-sdk.nso" : "Off", "Copy to an unused LayeredFS slot",
        !l->id ? "Available after the first import" : l->keep_prepared ?
            "Protected from automatic cleanup" : "Can be cleared when preparing another game",
        active ? (l->folder[0] ? "Start through LayeredFS" : "Prepare the game for LayeredFS") :
            (l->direct ? "Start with the direct loader" : "LayeredFS is required")};
    int y = 248;
    for (int i = 0; i < IZ_LAYERED_ROWS; ++i) {
        if (l->nsz ? i == 0 || i == 6 : i == IZ_LAYERED_KEEP_ROW) continue;
        game_menu_row(y, labels[i], values[i], l->cursor == i, false);
        y += 58;
    }

    const char *warning = !l->support.usable ? l->support.why :
        !active ? NULL : l->preview.why[0] ? l->preview.why :
        l->preview.card_out ? "The donor's game card is not inserted." :
        l->preview.bits_unknown ? "The donor's 32-bit compatibility could not be verified." :
        l->preview.services[0] ? "The donor may deny services used by this game." :
        l->preview.small == 2 ? "The game's save size is unknown. Check it before launch." :
        l->preview.small ? "The donor's save may be too small. Check it before launch." :
        l->preview.self && !l->settings.self_slot ? "The system saves of this game will be used." :
        l->folder[0] ? "The donor's existing saves are backed up and restored after play." : NULL;
    if (warning && *warning) layered_text(y + 9, warning, GOLD);
}
