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

// These views use only the completed editor snapshot, never SD reads while drawing.
static const char *mod_atmosphere_status(const IzAtmosphereMods *a) {
    if (!a->program || a->message[0]) return "Unavailable";
    if (a->disabled_flag) return "Blocked by flag";
    if (!a->romfs) return "No files";
    return a->enabled ? "On" : "Off";
}

static bool layered_own_save_selected(const IzLayeredSession *l) {
    return l->settings.self && (l->preview_ready ? l->preview.self :
        l->settings.mode == IZ_DONOR_TITLE && iz_layered_donor_is_self(l->settings.donor, l->id));
}

static void layered_save_summary(const IzLayeredSession *l, char *out, size_t size) {
    if (!l->external.title && !l->nsz && iz_layered_method(l) == IZ_LAYERED_DIRECT)
        snprintf(out, size, "Direct-loader save");
    else if (layered_own_save_selected(l) && !l->settings.self_slot)
        snprintf(out, size, "System save · installed copy");
    else {
        const bool own = layered_own_save_selected(l);
        snprintf(out, size, "SD card · Slot %u%s", own ? l->settings.self_slot : iz_layered_effective_slot(l),
                 own ? " · installed copy" : l->profile_slot > 0 ? " · mod profile" : "");
    }
}

static void draw_layered_saved_data(const IzLayeredSession *l) {
    char summary[128], slot[96], installed[96];
    layered_save_summary(l, summary, sizeof summary);
    snprintf(slot, sizeof slot, "LayeredFS  ·  Slot %u%s", iz_layered_effective_slot(l),
             l->profile_slot > 0 ? " · chosen by mod profile" : l->automatic_slot_from ? " · automatic" : "");
    if (l->settings.self_slot) snprintf(installed, sizeof installed, "Use SD slot %u", l->settings.self_slot);
    else snprintf(installed, sizeof installed, "Use its system save");
    text(GAME_MENU_X, GAME_MENU_CONTEXT_Y, "LayeredFS / Saved data", TEAL, PANEL, FOOTER_TEXT, 872);
    rounded_panel(524, 268, 872, 112, 14, CARD, CARD);
    text(548, 283, summary, TEXT, CARD, BODY_TEXT, 824);
    const char *scope = !l->external.title && !l->nsz && iz_layered_method(l) == IZ_LAYERED_DIRECT ?
        "The options below apply to LayeredFS launches." : layered_own_save_selected(l) ?
        "Using this game's installed copy as the donor." : l->metadata.kind == 4 ?
        "32-bit · Reopen BreRun after play to copy saves back to this slot." :
        "Used when launching through another game as the donor.";
    text(548, 330, scope, MUTED, CARD, FOOTER_TEXT, 824);
    const struct { int row; const char *label, *value; IzMenuIcon icon; } options[] = {
        {IZ_LAYERED_SLOT_ROW, "Slot", slot, MENU_ICON_SAVE},
        {IZ_LAYERED_SD_ROW, "Save handling", iz_layered_card_saves(l) ? "Direct to SD card" :
            "Through donor · copied back to SD", MENU_ICON_HARD_DRIVE},
        {IZ_LAYERED_SELF_SLOT_ROW, "When using the installed copy", installed, MENU_ICON_GAMEPAD_2},
        {IZ_LAYERED_IMPORT_ROW, "Import direct-loader save", "Review a copy into an unused slot", MENU_ICON_DOWNLOAD},
    };
    int y = 380 + GAME_MENU_SECTION_GAP;
    for (unsigned i = 0; i < sizeof options / sizeof *options; ++i) {
        if (!iz_layered_row_visible(l, options[i].row)) continue;
        game_menu_icon_row(y, options[i].label, options[i].value, l->cursor == options[i].row, false, options[i].icon);
        y += GAME_MENU_ROW_STEP;
    }
    const char *help = l->cursor == IZ_LAYERED_SLOT_ROW ? (l->profile_slot > 0 ?
        "The active mod profile selects this slot. Choose Game setting in that profile to use a different slot here." :
        "Slots keep separate playthroughs. Changing the slot does not move or delete saved data.") :
        l->cursor == IZ_LAYERED_SD_ROW ? (iz_layered_card_saves(l) ?
        l->metadata.kind == 2 ? "With a different donor, user profiles and shared device data use the selected microSD slot." :
        "Account saves go directly to the selected SD slot. Other saved data may still use the donor." :
        iz_layered_standin_on(l) ?
        "Progress uses the donor while playing. Close the game and reopen BreRun to copy it back to the selected SD slot." :
        "Direct SD writing requires Service stand-in. Progress uses the donor; reopen BreRun after closing the game to copy it back to SD.") :
        l->cursor == IZ_LAYERED_SELF_SLOT_ROW ?
        "Only applies when this game's installed copy is the donor. Choose its existing system save or a separate SD slot. Reopen BreRun after playing to restore the copy." :
        "Copies progress from the direct loader into an unused LayeredFS slot. The original save is kept. Review the copy before confirming.";
    layered_text(y + GAME_MENU_SECTION_GAP, help, MUTED);
}

/* Source notes may contain long URLs or Cyrillic names without spaces. */
static void draw_source_value(const char *value, int y, int rows) {
    for (int i = 0; *value && i < rows; ++i, y += 30) {
        char line[256];
        const char *end = value, *space = NULL;
        int width = 0;
        while (*end) {
            const char *next = end;
            unsigned point = next_utf8(&next);
            const unsigned char *glyph_info = font_find(point, FOOTER_TEXT);
            if (glyph_info) width += glyph_info[12];
            if (width > 872 || (size_t)(next - value) >= sizeof line) break;
            end = next;
            if (point == ' ') space = end;
        }
        if (*end && space) end = space;
        if (end == value) break;
        size_t used = (size_t)(end - value);
        memcpy(line, value, used);
        line[used] = 0;
        text(524, y, line, TEXT, PANEL, FOOTER_TEXT, 872);
        value = end;
        while (*value == ' ') ++value;
    }
}

static void draw_patch_source(const IzLayeredSession *l) {
    text(GAME_MENU_X, GAME_MENU_CONTEXT_Y, ui_label("Package source"), TEAL, PANEL, FOOTER_TEXT, GAME_MENU_WIDTH);
    text(524, 288, iz_patch_catalog_name(l->cursor), TEXT, PANEL, FOOTER_TEXT, 872);
    text(524, 347, "SHA-256", MUTED, PANEL, FOOTER_TEXT, 872);
    const char *digest = iz_patch_source_digest();
    if (*digest) {
        char first[33];
        snprintf(first, sizeof first, "%.32s", digest);
        text(524, 384, first, TEXT, PANEL, FOOTER_TEXT, 872);
        text(524, 413, digest + 32, TEXT, PANEL, FOOTER_TEXT, 872);
    } else text(524, 384, ui_label("Unavailable"), MUTED, PANEL, FOOTER_TEXT, 872);
    const IzPatchOrigin state = iz_patch_source_state();
    const char *status = state == IZ_PATCH_ORIGIN_MATCH ? "SHA-256 matches a local source note." :
        state == IZ_PATCH_ORIGIN_NO_LIST ? "Source unknown. This game has no source notes." :
        state == IZ_PATCH_ORIGIN_UNLISTED ? "Source unknown. No note matches this SHA-256." :
        state == IZ_PATCH_ORIGIN_BAD_LIST ? "Source unknown. Check this game's patch-sources.tsv." :
        "Source unknown. The file could not be hashed.";
    text(524, 472, ui_label(status), state == IZ_PATCH_ORIGIN_MATCH ? TEAL : GOLD, PANEL, FOOTER_TEXT, 872);
    if (state != IZ_PATCH_ORIGIN_MATCH) return;
    char record[100];
    const int count = iz_patch_source_count();
    const char *label = ui_label("Package");
    if (count > 1) {
        snprintf(record, sizeof record, "%s  %d / %d", label, l->source_record + 1, count);
        label = record;
    }
    text(524, 533, label, MUTED, PANEL, FOOTER_TEXT, 872);
    draw_source_value(iz_patch_source_package(l->source_record), 568, 3);
    text(524, 674, ui_label("Recorded source"), MUTED, PANEL, FOOTER_TEXT, 872);
    draw_source_value(iz_patch_source_location(l->source_record), 709, 7);
}

static const char *const layered_actions[] = {
    [LAYERED_DIRECT_BACKUP] = "Working with Direct save backups",
    [LAYERED_RETURN_SNAPSHOT] = "Copying and verifying the save slot",
    [LAYERED_RETURN_CHOICES] = "Finding game folders",
    [LAYERED_RETURN_FILES] = "Returning game files",
    [LAYERED_PATCH_SOURCE] = "Reading package source notes",
    [LAYERED_PATCH_CHANGE] = "Saving the game-local patch selection",
    [LAYERED_PATCH_CATALOG] = "Reading installed patch files and game Build IDs",
    [LAYERED_HOME_TITLES] = "Reading installed games",
    [LAYERED_HOME_VERSIONS] = "Reading installed revisions",
    [LAYERED_HOME_PACKS] = "Opening the installed game resource packs",
    [LAYERED_HOME_REVIEW] = "Reviewing installed game resources",
    [LAYERED_HOME_CHANGE] = "Updating managed HOME resources",
    [LAYERED_BUILD_IMAGE] = "Preparing a full resource image",
    [LAYERED_DIRECT_INSPECT] = "Checking the game and Direct libraries",
    [LAYERED_DELETE_DUPLICATES] = "Verifying prepared games before removal",
    [LAYERED_MOD_SETS] = "Reading RomFS mod sets",
    [LAYERED_MOD_REFRESH] = "Refreshing mods",
    [LAYERED_MOD_PREPARE] = "Reading RomFS mod sets",
    [LAYERED_IPS] = "Checking IPS patches",
    [LAYERED_UPDATE_READ] = "Reading updates and DLC",
    [LAYERED_UPDATE_CHANGE] = "Saving content settings",
    [LAYERED_ATMOSPHERE_READ] = "Reading the Atmosphere folder",
    [LAYERED_ATMOSPHERE_CHANGE] = "Saving the Atmosphere preference",
    [LAYERED_MOD_PROFILES] = "Reading RomFS profiles",
    [LAYERED_MOD_INBOX] = "Reading the mod archive inbox",
    [LAYERED_MOD_INSPECT] = "Inspecting the resource archive",
    [LAYERED_MOD_INSTALL] = "Verifying and installing resources",
    [LAYERED_MOD_DELETE_REVIEW] = "Reviewing the selected mod for deletion",
    [LAYERED_MOD_DELETE] = "Deleting the selected mod",
    [LAYERED_RESTORE] = "Restoring the previous donor",
    [LAYERED_OPEN] = "Opening LayeredFS",
    [LAYERED_DONORS] = "Reading installed donors",
    [LAYERED_PREVIEW] = "Checking donor compatibility and saves",
    [LAYERED_SPACE] = "Measuring additional space on microSD",
    [LAYERED_ENLARGE] = "Backing up and enlarging donor saves",
    [LAYERED_LAUNCH] = "Preparing the donor for launch",
    [LAYERED_EXTERNAL_CHECK] = "Rechecking the external game",
    [LAYERED_SAVE_SWITCH_SETTINGS] = "Saving game settings",
    [LAYERED_IMPORT_SAVE] = "Transferring the direct-loader save",
    [LAYERED_HISTORY_SAVE] = "Checking saved data",
    [LAYERED_HISTORY_TARGETS] = "Checking save destination slots",
};

static void draw_return_snapshot(const Browser *b) {
    const int x = 440, width = 1040;
    const bool attempted = b->return_snapshot_message[0] != 0;
    const char *title = "Back up this session";
    if (attempted) title = b->return_snapshot_finished ? "Session snapshot result" : "Snapshot failed";
    rounded_panel(x - 60, 218, width + 120, 582, 24, PANEL, br_palette->panel_end);
    text(x, 265, ui_label(title), TEXT, PANEL, TITLE_TEXT, width);
    char slot[128];
    snprintf(slot, sizeof slot, "%016llX   /   %s %u", (unsigned long long)b->return_snapshot.game,
             ui_label("Slot"), b->return_snapshot.slot);
    if (b->return_snapshot_name[0]) text(x, 345, b->return_snapshot_name, TEXT, PANEL, BODY_TEXT, width);
    text(x, 397, slot, TEAL, PANEL, BODY_TEXT, width);
    rect(x, 461, width, 1, OUTLINE);
    if (!attempted) {
        wrapped_title(x, 490, ui_label("Confirm you played this session and the game is closed."), BODY_TEXT, width);
        wrapped_title(x, 575, ui_label("Continue if this slot still holds that session's progress. BreRun will copy and verify it."), BODY_TEXT, width);
    }
    if (attempted) wrapped_title(x, 502, ui_label(b->return_snapshot_message), BODY_TEXT, width);
}

static void draw_layered_wait(const LayeredWork *work) {
#ifdef IZ_DIRECT_ENGINE
    if (work->action==LAYERED_DIRECT_INSPECT && work->nsp.writing) {
        rounded_panel(440,238,1040,524,24,PANEL,br_palette->panel_end);
        const BrNspSample *rate=&work->visible_nsp_rate;
        char total[48], line[144], elapsed[24], eta[24];
        text(500,290,work->back_requested ? "Stopping conversion" : "Creating NSP",TEXT,PANEL,TITLE_TEXT,740);
        snprintf(line,sizeof line,"%u%%",rate->percent);
        text(1272,290,line,TEAL,PANEL,TITLE_TEXT,150);
        text(500,388,work->visible_line[0] ? work->visible_line : "Checking available space",TEXT,PANEL,BODY_TEXT,920);
        rect(500,462,920,12,CONTROL);
        rect(500,462,(int)(920*rate->percent/100),12,TEAL);
        br_nsp_time(eta,rate->eta);
        br_nsp_time(elapsed,work->seconds);
        if (rate->finishing) strcpy(line,"Saving the verified archive…");
        else if (work->seconds>rate->stamp_ns/1000000000+3) strcpy(line,"Waiting for microSD…");
        else if (rate->mib_s>0)
            snprintf(line,sizeof line,"%.1f MiB/s     ·     Time remaining   %s",rate->mib_s,rate->eta ? eta : "under 1 s");
        else strcpy(line,"Measuring speed and time remaining…");
        text(500,514,line,TEAL,PANEL,BODY_TEXT,920);
        bytes_label(total,sizeof total,work->nsp.required);
        snprintf(line,sizeof line,"Total to write   %s     ·     Elapsed   %s",total,elapsed);
        text(500,578,line,MUTED,PANEL,BODY_TEXT,920);
        text(500,674,"Includes writing and verification. Original archives are kept.",MUTED,PANEL,FOOTER_TEXT,920);
        return;
    }
#endif
    if (work->compact_progress) {
        char elapsed[24];
        snprintf(elapsed, sizeof elapsed, "%u s", work->seconds);
        const int time_width = text_width(elapsed, FOOTER_TEXT);
        rounded_panel(464, 417, 992, 88, 20, PANEL, br_palette->panel_end);
        text(524, 443, ui_label(layered_actions[work->action]), TEXT, PANEL, BODY_TEXT, 844 - time_width);
        text(1396 - time_width, 443, elapsed, TEAL, PANEL, FOOTER_TEXT, time_width);
        return;
    }
    rounded_panel(464, 251, 992, 285, 24, PANEL, br_palette->panel_end);
    text(524, 300, ui_label(layered_actions[work->action]), TEXT, PANEL, TITLE_TEXT, 872);
    char elapsed[96];
    snprintf(elapsed, sizeof elapsed, "Elapsed %u s", work->seconds);
    if (work->visible_operations) {
        const size_t length = strlen(elapsed);
        snprintf(elapsed + length, sizeof elapsed - length, "  /  File operations %u", work->visible_operations);
    }
    text(524, 370, elapsed, TEAL, PANEL, BODY_TEXT, 872);
    if (work->visible_line[0]) text(524, 429, work->action == LAYERED_BUILD_IMAGE ? ui_label(work->visible_line) : work->visible_line, MUTED, PANEL, FOOTER_TEXT, 872);
}

static const char *layered_donor_name(const IzLayeredSession *l, char identifier[24]) {
    if (l->preview.name[0]) return l->preview.name;
    if (l->settings.mode != IZ_DONOR_TITLE || !l->settings.donor) return "Automatic selection";
    for (int i = 0; i < l->donor_count; ++i)
        if (l->donors[i] == l->settings.donor) return l->donor_names[i];
    snprintf(identifier, 24, "%016llx", (unsigned long long)l->settings.donor);
    return identifier;
}

static void space_cell(int x, int y, const char *label, IzSpaceAmount amount) {
    char value[48], line[160];
    if (amount.kind == IZ_SPACE_UNKNOWN) snprintf(value, sizeof value, "%s", ui_label("Unknown"));
    else bytes_label(value, sizeof value, amount.bytes);
    snprintf(line, sizeof line, "%s  %s%s", ui_label(label),
             amount.kind == IZ_SPACE_LIMIT ? ui_label("up to ") : "", value);
    text(x, y, line, TEXT, PANEL, FOOTER_TEXT, 407);
}

static void draw_layered_space(const IzLayeredSession *l, int y) {
    const IzPreparationSpace *s = &l->space;
    const uint64_t shortfall = iz_space_shortfall(s, l->copy_bytes, l->free_bytes);
    space_cell(544, y, "New import", s->imported);
    space_cell(967, y, "Prepared files", s->prepared);
    space_cell(544, y + 34, "Mod copies", s->mods);
    space_cell(967, y + 34, "Save backup", s->saves);
    space_cell(544, y + 68, "Other temporary files", s->temporary);
    space_cell(967, y + 68, "Extra payload", s->total);
    space_cell(544, y + 102, "Free on microSD",
               (IzSpaceAmount){l->free_bytes, l->free_known ? IZ_SPACE_ESTIMATE : IZ_SPACE_UNKNOWN});
    if (l->free_known && shortfall) {
        char line[96];
        snprintf(line, sizeof line, "%s  %llu B", ui_label("Shortfall"),
                 (unsigned long long)shortfall);
        text(967, y + 102, line, GOLD, PANEL, FOOTER_TEXT, 407);
    }
    const IzSpaceWarning warning = iz_space_warning(s, l->copy_bytes, l->free_bytes, l->free_known);
    const char *note = warning == IZ_SPACE_SHORT ?
        (l->replace_previous ? "Free space in the previous game's SD card storage." :
                               "More free space is needed to prepare this game.") :
        warning == IZ_SPACE_MAY_EXCEED ? "The estimated extra files may exceed the available space." :
        l->space_checks_donor ? "Save routing is confirmed with the donor before launch." :
        s->saves.kind == IZ_SPACE_UNKNOWN ? "The donor's save size will be checked during launch." :
        NULL;
    if (note) text(544, y + 139, ui_label(note), warning != IZ_SPACE_NO_WARNING ? GOLD : MUTED, PANEL, FOOTER_TEXT, 832);
    text(544, y + (note ? 169 : 139), ui_label("Allow extra space for metadata and filesystem allocation."),
         MUTED, PANEL, FOOTER_TEXT, 832);
}

static void draw_layered(const Browser *b) {
    const IzLayeredSession *l = &b->layered;
    const bool launch = iz_layered_launch_only(l);
    if (l->edits.pending) {
        const bool slots=l->screen==IZ_LFS_SAVED_DATA;
        const bool defaults=l->screen==IZ_LFS_DEFAULTS;
        const IzLayeredEdits *e=&l->edits;
        game_menu_page("Save changes?",defaults ? "Library defaults" : l->name,MENU_ICON_SAVE);
        char value[140];
        if (slots) layered_save_summary(l,value,sizeof value);
        else snprintf(value,sizeof value,"%s",defaults ? "Use these defaults for future launches" : "Apply the new launch settings");
        game_menu_icon_row(GAME_MENU_BODY_Y,"Save changes",value,!e->discard,false,MENU_ICON_CHECK);
        game_menu_icon_row(GAME_MENU_BODY_Y+GAME_MENU_ROW_STEP,"Discard changes",
            slots ? "Keep the previous saved data settings" : "Keep the previous settings",e->discard,false,MENU_ICON_X);
        if (e->failed) text(GAME_MENU_X,430,!defaults && !l->id ? "Import the game first to save its settings." :
            "Could not save. Check the SD card and try again.",ALERT_INK,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        else if (slots) text(GAME_MENU_X,430,"Changing slots does not move or delete saved data.",MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        return;
    }
    const int x = GAME_MENU_X, width = GAME_MENU_WIDTH;
    const char *title = l->screen == IZ_LFS_CHOOSE_DIRECT ? "Switch 1 Direct" :
        l->screen == IZ_LFS_SAVED_DATA ? "Saved data" :
        l->screen == IZ_LFS_MOD_UPLOAD ? "Add mods" : l->home_catalog ? "Installed game mods" :
        iz_layered_mod_screen(l->screen) ? "Mods" : launch ? "Launch with LayeredFS" :
        (l->nsz || l->prepared_switch1 || l->prepared_switch2 || l->external.title) ? "LayeredFS settings" : "Launch settings";
    const char *subtitle = l->screen == IZ_LFS_HOME_TITLES ? "Console library" : l->name;
    const IzMenuIcon icon = l->screen == IZ_LFS_SAVED_DATA ? MENU_ICON_SAVE :
        iz_layered_mod_screen(l->screen) || l->home_catalog ? MENU_ICON_PUZZLE : MENU_ICON_SETTINGS_2;
    game_menu_page(title, subtitle, icon);
    if ((l->screen==IZ_LFS_SETTINGS || l->screen==IZ_LFS_SAVED_DATA || l->screen==IZ_LFS_DEFAULTS) && iz_edit_dirty(l)) {
        const char *label="Unsaved changes";
        int w=text_width(label,DETAIL_TEXT);
        text(x+width-w,218,label,GOLD,PANEL,DETAIL_TEXT,w+2);
    }
    if (l->screen == IZ_LFS_SAVED_DATA) { draw_layered_saved_data(l); return; }
    if (l->screen == IZ_LFS_RETURN_SELECT || l->screen == IZ_LFS_RETURN_CONFIRM) {
        char label[144];
        snprintf(label, sizeof label, "Return the game files left in donor %016llx", (unsigned long long)l->return_donor);
        text(x, GAME_MENU_CONTEXT_Y, label, TEAL, PANEL, FOOTER_TEXT, width);
        if (l->screen == IZ_LFS_RETURN_CONFIRM) {
            layered_text(304, l->return_home, TEXT);
            layered_text(468, "A returns the game files to this folder and puts the donor's original mods back. The donor's saves stay in place.", MUTED);
            if (l->message[0]) layered_text(600, ui_label(l->message), GOLD);
        } else {
            const size_t first = (size_t)l->cursor / 7 * 7;
            for (size_t i = first; i <= iz_return_count() && i < first + 7; ++i) {
                const char *folder = i ? iz_return_choice(i-1) : "Create a new game folder";
                game_menu_row(GAME_MENU_BODY_Y + (int)(i-first) * GAME_MENU_ROW_STEP, folder, i==1 && iz_return_suggested() ? "Suggested" : "", (int)i==l->cursor, false);
            }
            const char *selected = l->cursor ? iz_return_choice((size_t)l->cursor-1) : IZ_SHARED_DATA "/games";
            if (selected) layered_text(770, selected, MUTED);
            if (l->message[0]) layered_text(860, ui_label(l->message), GOLD);
        }
        return;
    }
    if (l->screen == IZ_LFS_PATCH_SOURCE) { draw_patch_source(l); return; }
    if (l->screen == IZ_LFS_PATCHES || l->screen == IZ_LFS_PATCH_DETAIL || l->screen == IZ_LFS_PATCH_CONFIRM) {
        text(x, GAME_MENU_CONTEXT_Y, ui_label("Patch compatibility"), TEAL, PANEL, FOOTER_TEXT, width);
        if (l->screen == IZ_LFS_PATCH_CONFIRM) {
            layered_text(306,iz_patch_catalog_name(l->cursor),TEXT);
            layered_text(460,iz_patch_catalog_held(l->cursor) ?
                "Enable this patch? For Direct, this replaces the current variant in the same group." :
                "Skip this game-local patch on future launches? Its file stays in the game folder.",GOLD);
        } else if (l->screen == IZ_LFS_PATCH_DETAIL) {
            layered_text(306,iz_patch_catalog_name(l->cursor),TEXT);
            layered_text(434,iz_patch_catalog_status(l->cursor),GOLD);
            layered_text(545,iz_patch_catalog_detail(l->cursor),MUTED);
        } else {
            layered_text(290,iz_patch_catalog_summary(),MUTED);
            const int count = iz_patch_catalog_count();
            const int first = l->cursor / 5 * 5;
            for (int i=first; i<count && i<first+5; ++i)
                game_menu_row(407+(i-first)*GAME_MENU_ROW_STEP,iz_patch_catalog_name(i),iz_patch_catalog_status(i),i==l->cursor,false);
            if (!count) layered_text(416,"No IPS or IPS32 files found in the game or kaiHEN patch directories.",TEXT);
            layered_text(765,l->message[0] ? l->message : "Game files, prepared ExeFS and loose NROs on the card are checked on each scan.",MUTED);
        }
        return;
    }
    if (l->screen == IZ_LFS_HOME_TITLES || l->screen == IZ_LFS_HOME_VERSIONS || l->screen == IZ_LFS_HOME_PACKS) {
        const bool games = l->screen == IZ_LFS_HOME_TITLES;
        const bool versions = l->screen == IZ_LFS_HOME_VERSIONS;
        const int count = games ? iz_home_titles_count() : versions ? iz_home_versions_count() : iz_home_packs_count();
        text(x, GAME_MENU_CONTEXT_Y, games ? ui_label("Installed applications") : versions ? ui_label("Installed content revisions") : ui_label("Resource packs for HOME"), TEAL, PANEL, FOOTER_TEXT, width);
        const int first = l->cursor / 5 * 5;
        for (int i = first; i < count && i < first + 5; ++i) {
            char label[144], value[384];
            if (games) {
                const IzHomeTitle *title = iz_home_title_at(i);
                snprintf(label, sizeof label, "%s", title->name);
                snprintf(value, sizeof value, "%016llX", (unsigned long long)title->id);
            } else if (versions) {
                const IzHomeRevision *row = iz_home_version_at(i);
                snprintf(label, sizeof label, "%s v%u", row->patch ? "Update" : "Base", row->version);
                snprintf(value, sizeof value, "%016llX  %s", (unsigned long long)row->program,
                    !iz_home_version_current(i) ? "Other content" : row->program == l->home_observed ? "Current / HOME seen" : "Current");
            } else {
                const IzHomePackRow pack = iz_home_pack_at(i);
                snprintf(label, sizeof label, "%s", pack.name);
                if (pack.active) snprintf(value, sizeof value, "%s  ·  %s", ui_label("Installed for HOME"), pack.data);
                else snprintf(value, sizeof value, "%s", pack.missing ? ui_label("Folder missing") : "");
            }
            game_menu_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP*(i-first), label, value, i==l->cursor, false);
        }
        if (!count) layered_text(350, games ? "No HOME applications were found." :
            versions ? "No installed base or update metadata is available." : "No local packs yet. Add each pack under mods/<name>/romfs/.", MUTED);
        if (games) layered_text(715, "Choose an installed game. Game files in your BreRun library are optional.", MUTED);
        else if (versions && count && !iz_home_versions_have_base()) layered_text(715, "No installed base was reported for these updates. Check the game or card and press X to refresh.", GOLD);
        else if (versions) layered_text(715, "Current is the newest installed revision for that Program ID. HOME seen means LayeredFS last reported that program. Older revisions are listed for reference.", MUTED);
        else {
            const IzHomePackRow pack = iz_home_pack_at(l->cursor);
            draw_source_value(pack.data ? pack.data : l->data, 705, 3);
        }
        if (l->message[0]) layered_text(848, l->message, GOLD);
        return;
    }
    if (l->screen == IZ_LFS_HOME_CONFIRM) {
        text(x, GAME_MENU_CONTEXT_Y, ui_label("Installed game resources for HOME"), TEAL, PANEL, FOOTER_TEXT, width);
        char detail[256];
        snprintf(detail, sizeof detail, "%s  ·  Program ID %016llx  ·  %u files", l->home_pack.pack, (unsigned long long)l->home_pack.program, l->home_pack.files);
        layered_text(306, detail, TEXT);
        if (l->home_pack.version_bound) {
            snprintf(detail, sizeof detail, "Installed %s v%u", l->home_pack.revision.patch ? "update" : "base", l->home_pack.revision.version);
            layered_text(374, detail, TEAL);
        }
        layered_text(442, l->home_pack.enabled ? "Remove this pack's verified files from the installed game?" :
            "Apply this resource pack to the installed game? It will be active when you start the game from HOME.", GOLD);
        draw_source_value(l->home_pack.data, 565, 3);
        return;
    }
    if (l->screen == IZ_LFS_MOD_UPLOAD) {
        text(x, GAME_MENU_CONTEXT_Y, "ZIP and 7z archives", TEAL, PANEL, FOOTER_TEXT, width);
        game_menu_icon_row(GAME_MENU_BODY_Y, "USB drive", "Choose an archive on a connected drive",
                           l->cursor == 0, false, MENU_ICON_HARD_DRIVE);
        game_menu_icon_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP, "Network transfer", "Upload from a browser using a PIN",
                           l->cursor == 1, false, MENU_ICON_DOWNLOAD);
        return;
    }
    if (l->screen == IZ_LFS_MODZIP || l->screen == IZ_LFS_MODZIP_CONFIRM) {
        text(x, GAME_MENU_CONTEXT_Y, "Mod archives", TEAL, PANEL, FOOTER_TEXT, width);
        if (l->screen == IZ_LFS_MODZIP_CONFIRM) {
            char summary[240];
            snprintf(summary, sizeof summary, "%s  ·  %u files  ·  %llu bytes", l->mod_archive.name, l->mod_archive.files, (unsigned long long)l->mod_archive.bytes);
            layered_text(306, summary, TEXT);
            layered_text(444, l->mod_archive.previous ? "Replace the installed copy of this pack after all resources pass verification?" :
                "Install this pack? New packs start disabled. Enable it from the mod set list.", GOLD);
            return;
        }
        const int first = l->cursor / 5 * 5;
        for (int i = first; i < iz_modarchives_count() && i < first + 5; ++i)
            game_menu_row(GAME_MENU_BODY_Y + (i-first)*GAME_MENU_ROW_STEP, iz_modarchive_name(i), iz_modarchive_status(i), i == l->cursor, false);
        layered_text(655, "Archives install automatically. Use A only to retry or review a replacement.", MUTED);
        layered_text(760, iz_modarchives_count() ? iz_modarchive_status(l->cursor) : l->message, GOLD);
        return;
    }
    if (l->screen == IZ_LFS_PREPARE_IMAGE) {
        text(x, GAME_MENU_CONTEXT_Y, ui_label("Prepare a full RomFS image?"), TEAL, PANEL, FOOTER_TEXT, width);
        layered_text(306,ui_label("Save this mod order and build a separate copy of the base image with its update and selected resources."),TEXT);
        layered_text(485,ui_label("Allow space for a second image. Press B while it is being prepared to cancel."),MUTED);
        layered_text(630,ui_label("Whole RomFS uses the verified copy on a compatible host. Standard mode moves the copy into place and returns it when you reopen BreRun."),MUTED);
        return;
    }
    if (l->screen == IZ_LFS_CLEAN_CONFIRM) {
        text(x, GAME_MENU_CONTEXT_Y, "Launch without user mods once?", TEAL, PANEL, FOOTER_TEXT, width);
        layered_text(310, "BreRun will skip the enabled sets, the game's mods/ folder and its optional ExeFS patches for this launch.", TEXT);
        layered_text(475, "The usual donor, save route and profile slot binding apply. The next normal launch uses the saved mod selection.", MUTED);
        return;
    }
    if (l->screen == IZ_LFS_MODPROFILES || l->screen == IZ_LFS_MODPROFILE_REPLACE || l->screen == IZ_LFS_MODPROFILE_DELETE) {
        text(x, GAME_MENU_CONTEXT_Y, "RomFS profiles", TEAL, PANEL, FOOTER_TEXT, width);
        if (l->screen != IZ_LFS_MODPROFILES) {
            layered_text(300, l->screen == IZ_LFS_MODPROFILE_DELETE ? ui_label("Delete this saved profile?") : ui_label("Replace this profile with the current mod order and selected slot binding?"), GOLD);
            layered_text(410, iz_modprofile_name(l->cursor - 1), TEXT);
            return;
        }
        const int first = l->cursor / 6 * 6;
        for (int i = first; i <= iz_modprofiles_count() && i < first + 6; ++i) {
            char slot[32] = "";
            if (i) {
                const int bound = iz_modprofile_slot(i - 1);
                if (bound < 0) snprintf(slot, sizeof slot, "Unreadable");
                else if (bound) snprintf(slot, sizeof slot, "Slot %d", bound);
                else snprintf(slot, sizeof slot, "Game setting");
            }
            game_menu_row(GAME_MENU_BODY_Y + (i-first)*GAME_MENU_ROW_STEP, i ? iz_modprofile_name(i-1) : ui_label("Save as new profile"), slot, i == l->cursor, false);
        }
        char bind[128];
        if (l->edit_profile_slot) snprintf(bind, sizeof bind, "L/R  ·  Save new or updated profiles with slot %d", l->edit_profile_slot);
        else snprintf(bind, sizeof bind, "L/R  ·  Save new or updated profiles using the game's slot setting");
        layered_text(720, bind, TEAL);
        if (l->profile_slot > 0) layered_text(770, "ZR  ·  Save current selection using the game slot setting", TEAL);
        layered_text(822, l->message, GOLD);
        return;
    }
    if (l->screen == IZ_LFS_MODFILES) {
        const IzModFiles *files = b->mod_files.result;
        if (!files) {
            text(x, GAME_MENU_CONTEXT_Y, ui_label("RomFS files and conflicts"), TEAL, PANEL, FOOTER_TEXT, width);
            layered_text(306, ui_label(b->mod_files.unavailable
                ? "Could not start SD scan. Press X to retry." : "Reading RomFS files and checking conflicts."), MUTED);
            return;
        }
        const int count = iz_modfiles_count(files), first = l->cursor / 5 * 5;
        char heading[128];
        if (*iz_modfiles_profile(files))
            snprintf(heading, sizeof heading, ui_label("RomFS conflicts  ·  Matches profile %s"), iz_modfiles_profile(files));
        else snprintf(heading, sizeof heading, "%s", ui_label("RomFS files and conflicts"));
        text(x, GAME_MENU_CONTEXT_Y, heading, TEAL, PANEL, FOOTER_TEXT, width);
        text(x, 283, iz_modfiles_note(files), GOLD, PANEL, FOOTER_TEXT, width);
        text(x, 325, iz_modfiles_about(files), MUTED, PANEL, FOOTER_TEXT, width);
        for (int i = first; i < count && i < first + 5; ++i)
            game_menu_row(386 + GAME_MENU_ROW_STEP * (i-first), iz_modfiles_path(files, i), "", i == l->cursor, false);
        if (count) {
            layered_text(706, iz_modfiles_path(files, l->cursor), TEXT);
            layered_text(820, iz_modfiles_status(files, l->cursor), GOLD);
        }
        return;
    }
    if (l->screen == IZ_LFS_MODS_MENU) {
        static const IzMenuIcon icons[] = {
            [IZ_MODS_SETS] = MENU_ICON_ROTATE_CCW, [IZ_MODS_ATMOSPHERE] = MENU_ICON_FOLDER_OPEN,
            [IZ_MODS_IMPORT] = MENU_ICON_ARCHIVE, [IZ_MODS_PROFILES] = MENU_ICON_SAVE,
            [IZ_MODS_PATCHES] = MENU_ICON_CPU, [IZ_MODS_CLEAN] = MENU_ICON_ROCKET,
            [IZ_MODS_PREPARE] = MENU_ICON_PACKAGE_OPEN, [IZ_MODS_HOME] = MENU_ICON_GAMEPAD_2,
            [IZ_MODS_DELETE] = MENU_ICON_TRASH};
        text(x, GAME_MENU_CONTEXT_Y, ui_label("More"), TEAL, PANEL, FOOTER_TEXT, width);
        static const char *const labels[] = {
            [IZ_MODS_SETS] = "Refresh mod library", [IZ_MODS_ATMOSPHERE] = "Atmosphere details",
            [IZ_MODS_IMPORT] = "Mod archives", [IZ_MODS_PROFILES] = "Profiles",
            [IZ_MODS_PATCHES] = "Code patches", [IZ_MODS_CLEAN] = "Launch without mods",
            [IZ_MODS_PREPARE] = "Prepare full image", [IZ_MODS_HOME] = "Apply to HOME game",
            [IZ_MODS_DELETE] = "Delete selected mod"};
        static const char *const details[] = {
            [IZ_MODS_SETS] = "Read this game's folders again after uploading files.",
            [IZ_MODS_ATMOSPHERE] = "Inspect the source folder and its restrictions.",
            [IZ_MODS_IMPORT] = "Original archives, installation issues and manual replacement",
            [IZ_MODS_PROFILES] = "Save or apply a mod selection",
            [IZ_MODS_PATCHES] = "Advanced: executable patches must match the game version.",
            [IZ_MODS_CLEAN] = "Skip user mods for one launch",
            [IZ_MODS_PREPARE] = "Advanced: creates a separate image and uses extra SD space.",
            [IZ_MODS_HOME] = "Advanced: review changes for the selected pack before using it from HOME.",
            [IZ_MODS_DELETE] = "Delete this game's selected local pack from the SD card."};
        const bool pack = l->mods_loaded && l->mod_focus >= 0 && l->mod_focus < iz_modsets_count();
        for (int i = 0; i < IZ_MODS_MENU_COUNT; ++i) {
            const bool advanced = i == IZ_MODS_PATCHES || i == IZ_MODS_PREPARE || i == IZ_MODS_HOME;
            const int y = GAME_MENU_BODY_Y + i * GAME_MENU_ROW_STEP;
            game_menu_icon_row(y, ui_label(labels[i]), "", l->cursor == i, i == IZ_MODS_DELETE, icons[i]);
            if (advanced) text(1312, y + 14, "!", GOLD, l->cursor == i ? ACTIVE_CARD : CARD, BODY_TEXT, 30);
        }
        layered_text(812, ui_label((l->cursor == IZ_MODS_HOME || l->cursor == IZ_MODS_DELETE) && !pack ? "Select a local pack first" : details[l->cursor]),
                     l->cursor == IZ_MODS_PATCHES || l->cursor == IZ_MODS_HOME ? GOLD : MUTED);
        return;
    }
    if (l->screen == IZ_LFS_MOD_DELETE) {
        const IzModRemoval *removal = &l->mod_removal;
        text(x, 227, ui_label(removal->archive ? "Delete archive?" : "Delete selected mod?"), GOLD, PANEL, BODY_TEXT, width);
        text(x, 300, removal->name, TEXT, PANEL, TITLE_TEXT, width);
        char path[640], size[40], info[128];
        snprintf(path, sizeof path, "%s%s/%s/%s", !strncmp(l->data, "sdmc:", 5) ? "SD:" : "",
                 !strncmp(l->data, "sdmc:", 5) ? l->data + 5 : l->data,
                 removal->archive ? "downloads" : "mods", removal->name);
        bytes_label(size, sizeof size, removal->bytes);
        snprintf(info, sizeof info, "%s: %u  ·  %s", ui_label("Files"), removal->files, size);
        wrapped_title(x, 395, path, FOOTER_TEXT, width);
        layered_text(495, info, TEXT);
        layered_text(575, ui_label("This deletes the selected files from the SD card."), GOLD);
        layered_text(655, ui_label(removal->archive ? "Installed packs keep their own files." :
            "Source archives and Atmosphere resources stay in their folders."), MUTED);
        return;
    }
    if (l->screen == IZ_LFS_ATMOSPHERE) {
        const IzAtmosphereMods *a = &l->atmosphere;
        text(x, GAME_MENU_CONTEXT_Y, ui_label("Atmosphere resources"), TEAL, PANEL, FOOTER_TEXT, width);
        game_menu_row(GAME_MENU_BODY_Y, ui_label("Automatic RomFS mods"), ui_label(a->enabled ? "On" : "Off"), true, false);
        layered_text(390, a->root, TEAL);
        const char *status = !a->program ? "The game's ID is not available yet." :
            a->disabled_flag ? "Disabled by flags/fsmitm_disable.flag in Atmosphere." :
            !a->romfs ? "No romfs/ resource folder for this game." :
            !a->enabled ? "Disabled for this game in BreRun." : "RomFS resources will be read on the next launch.";
        layered_text(465, ui_label(status), TEXT);
        layered_text(550, ui_label("Local BreRun mod sets take priority. Clean launch skips both sources."), MUTED);
        layered_text(635, ui_label("Direct and LayeredFS use the same RomFS folder and priority order."), MUTED);
        if (a->image || a->code || a->cheats || a->manual)
            layered_text(725, ui_label("Other components found: romfs.bin, ExeFS, cheats or manual files are not connected by this option."), GOLD);
        if (a->message[0]) layered_text(825, ui_label(a->message), GOLD);
        return;
    }
    if (l->screen == IZ_LFS_MODSETS) {
        if (!l->mods_loaded) {
            text(x, 306, ui_label("Could not read the mod folders or selection."), GOLD, PANEL, FOOTER_TEXT, width);
            text(x, 380, ui_label("Retry to load mods for this game."), MUTED, PANEL, FOOTER_TEXT, width);
            return;
        }
        const int count = iz_modsets_count(), total = count + 2;
        const int first = l->cursor / IZ_CONTENT_PAGE * IZ_CONTENT_PAGE;
        const IzAtmosphereMods *a = &l->atmosphere;
        const bool atmosphere_active = a->program && !a->message[0] && a->enabled && a->romfs && !a->disabled_flag;
        int enabled = atmosphere_active;
        for (int i = 0; i < count; ++i) if (iz_modset_selected(i) && !iz_modset_missing(i)) ++enabled;
        char summary[120];
        snprintf(summary, sizeof summary, "%d enabled   ·   %s", enabled,
                 iz_modsets_dirty() ? "Back saves changes" : "Applies on next launch");
        text(x, GAME_MENU_CONTEXT_Y, summary, TEAL, PANEL, FOOTER_TEXT, width - 190);
        if (total > IZ_CONTENT_PAGE) {
            char page[48];
            snprintf(page, sizeof page, "Page %d / %d", first / IZ_CONTENT_PAGE + 1,
                     (total + IZ_CONTENT_PAGE - 1) / IZ_CONTENT_PAGE);
            text(x + width - text_width(page, FOOTER_TEXT), GAME_MENU_CONTEXT_Y, page, MUTED, PANEL, FOOTER_TEXT, 190);
        }
        for (int i = first; i < total && i < first + IZ_CONTENT_PAGE; ++i) {
            const int y = GAME_MENU_BODY_Y + (i - first) * GAME_MENU_ROW_STEP;
            const bool focus = l->cursor == i;
            if (i < count) {
                const bool missing = iz_modset_missing(i), on = iz_modset_selected(i);
                char detail[96];
                snprintf(detail, sizeof detail, "%s   ·   Priority %d", missing ? "Folder missing" : "RomFS", i + 1);
                game_toggle_row(y, focus, MENU_ICON_FOLDER_OPEN, iz_modset_name(i), detail, on, missing && !on);
            } else if (i == count) {
                const bool available = a->program && !a->message[0] && !a->disabled_flag && a->romfs;
                game_toggle_row(y, focus, MENU_ICON_PUZZLE, "Atmosphère",
                                available ? "RomFS   ·   Direct and LayeredFS" : mod_atmosphere_status(a),
                                a->enabled && a->program, !a->program);
            } else {
                game_menu_icon_row(y, "Add mods", "ZIP or 7z   ·   USB drive or browser", focus, false, MENU_ICON_DOWNLOAD);
            }
        }
        const char *hint = l->cursor >= 0 && l->cursor < count ?
            (iz_modset_missing(l->cursor) ? "Restore the folder or turn off its saved selection." :
             count > 1 ? "Higher priority wins when two mods replace the same file." : "Open Files to inspect this mod.") :
            l->cursor == count ? (a->message[0] ? a->message : "Local packs take priority over Atmosphère files.") :
            "You can also copy unpacked packs to this game's mods/ folder.";
        layered_text(762, l->message[0] ? ui_label(l->message) : hint, l->message[0] ? GOLD : MUTED);
        return;
    }
    if (l->screen == IZ_LFS_DUPLICATES) {
        char detail[156], bytes[40];
        bytes_label(bytes, sizeof bytes, br_review_bytes(b->duplicates, b->duplicate_count, b->duplicate_marked != 0));
        snprintf(detail, sizeof detail, "%zu candidates   ·   %zu marked   ·   %s %s",
                 b->duplicate_count, b->duplicate_marked, bytes, b->duplicate_marked ? "selected" : "in total");
        text(x, GAME_MENU_CONTEXT_Y, "Library duplicates", TEAL, PANEL, FOOTER_TEXT, width);
        layered_text(287, detail, TEXT);
        const size_t first = b->duplicate_cursor / 7 * 7;
        for (size_t i = first; i < b->duplicate_count && i < first + 7; ++i) {
            const Duplicate *d = b->duplicates+i;
            const Entry *entry = &d->game;
            char label[192];
            bytes_label(bytes, sizeof bytes, entry->bytes);
            snprintf(label,sizeof label,"%s%s  ·  %s  ·  %.110s",d->marked ? "Marked · " : "",
                     iz_archive_inventory_format(entry),bytes,display_name(entry));
            game_menu_row(333 + GAME_MENU_ROW_STEP * (i - first), label, entry->name, b->duplicate_cursor == i, d->marked);
        }
        if (!b->duplicate_count) layered_text(390,"No duplicate images or prepared NUP copies found.",TEXT);
        else {
            const Duplicate *row=b->duplicates+b->duplicate_cursor;
            layered_text(790,row->keep[0] ? "Keep the library image below. Remove only if every byte matches." :
                         "Keep the verified prepared game. The original NUP and its parts will be removed.",MUTED);
            if (row->keep[0]) layered_text(830,row->keep,TEAL);
        }
        return;
    }
    if (l->screen == IZ_LFS_CONFIRM_DUPLICATES || l->screen == IZ_LFS_DELETE_DUPLICATES) {
        char detail[192];
        char bytes[40];
        bytes_label(bytes, sizeof bytes, br_review_bytes(b->duplicates,b->duplicate_count,true));
        snprintf(detail, sizeof detail, "Up to %s   ·   %zu source image(s). Retained copies and saves stay on microSD.",
                 bytes, b->duplicate_marked);
        text(x, 248, ui_label("Delete marked images?"), DELETE_TEXT, PANEL, TITLE_TEXT, width);
        layered_text(330, detail, TEXT);
        layered_text(490, l->screen == IZ_LFS_CONFIRM_DUPLICATES ? "Press A to review the deletion." :
                     "X  Verify and remove matching copies     B  Go back", DELETE_TEXT);
        return;
    }
    if (l->screen == IZ_LFS_DEFAULTS) {
        const char *const methods[] = {"Automatic", "Direct loader", "LayeredFS"};
        text(x, GAME_MENU_CONTEXT_Y, "Library defaults", TEAL, PANEL, FOOTER_TEXT, width);
        game_menu_row(GAME_MENU_BODY_Y, "Launch method", methods[l->defaults.method], l->cursor == 0, false);
        game_menu_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP, "Whole RomFS", l->defaults.whole ? "On" : "Off", l->cursor == 1, false);
        layered_text(455, "Defaults apply to games without saved launch settings.", MUTED);
        return;
    }
    if (l->screen == IZ_LFS_CHOOSE_DONOR) {
        static const char *const choices[] = {"Automatic", "Current title", "Random compatible title"};
        const int offset = iz_layered_donor_modes(l);
        const int first = l->cursor / 9 * 9;
        const bool catalog = iz_layered_full_donors(l);
        const int running = catalog ? iz_layered_current_row(l) : -1;
        text(x, GAME_MENU_CONTEXT_Y, iz_layered_donor_candidates(l) ? "Choose a Switch 1 donor" :
             l->metadata.kind == 3 ? ui_label("Choose a donor for this Switch 2 Edition") :
             l->metadata.kind == 1 ? ui_label("Choose a 64-bit Switch 1 donor") :
             l->metadata.kind == 4 ? ui_label("Choose a 32-bit Switch 1 donor") : ui_label("Select a donor"),
             TEAL, PANEL, FOOTER_TEXT, width);
        if (catalog) {
            char page[48];
            snprintf(page, sizeof page, "Page %d / %d", first / 9 + 1, (offset + l->donor_count + 8) / 9);
            text(x + width - text_width(page, FOOTER_TEXT) - 2, GAME_MENU_CONTEXT_Y, page, MUTED, PANEL, FOOTER_TEXT, width);
        }
        for (int i = first; i < l->donor_count + offset && i < first + 9; ++i) {
            char id[24], detail[160];
            const bool automatic = i < offset;
            if (!automatic) snprintf(id, sizeof id, "%016llx", (unsigned long long)l->donors[i - offset]);
            const bool previous = !automatic && !iz_layered_prefer_running(l) &&
                l->settings.mode == IZ_DONOR_TITLE && l->donors[i - offset] == l->settings.donor;
            if (catalog && !automatic) {
                const LfsStartupUser row = l->donor_users[i-offset];
                const int y = GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * (i - first);
                const char *name = l->donor_names[i-offset];
                const char *status = row.blocked ? lfs_donor_reason(row.blocked, l->metadata.kind) :
                    row.low_memory ? (previous ? "Selected · Low stack or reserve" : "Low stack or reserve") :
                    br_donor_logo_risk(l->preview.game_logo, row) ?
                        (previous ? "Selected · Logo may stall" : "Logo may stall") :
                    previous ? "Selected donor" : id;
                snprintf(detail, sizeof detail, "%s%s  ·  %s", row.current ? "Current  ·  " : "",
                         lfs_family_name(row.family), status);
                if (row.blocked) unavailable_donor_row(y, name, detail, l->cursor == i);
                else if (row.recommended) recommended_donor_row(y, name, detail, l->cursor == i);
                else game_menu_row(y, name, detail, l->cursor == i, false);
                continue;
            }
            if (catalog && automatic) {
                const char *blocked = iz_layered_donor_block(l, i);
                if (i == IZ_DONOR_CURRENT && running >= 0)
                    snprintf(detail, sizeof detail, "%s  ·  %s", l->donor_names[running],
                             blocked ? blocked : l->donor_users[running].low_memory ? "Low stack or reserve" :
                             br_donor_logo_risk(l->preview.game_logo, l->donor_users[running]) ? "Logo may stall" :
                             lfs_family_name(l->donor_users[running].family));
                else snprintf(detail, sizeof detail, "%s", blocked ? blocked :
                    l->metadata.kind == 2 ? (i == IZ_DONOR_AUTO ?
                        "Prefer the current Switch 2 game or Edition" : "Pick from compatible games and Editions") :
                    i == IZ_DONOR_AUTO ? (l->settings.pinned_donor ?
                        "Clear the saved donor and prefer the current game" : "Prefer the current game when compatible") :
                        "Pick from compatible titles");
                const int y = GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * (i - first);
                if (blocked) unavailable_donor_row(y, choices[i], detail, l->cursor == i);
                else game_menu_row(y, choices[i], detail, l->cursor == i, false);
                continue;
            }
            if (!automatic && iz_layered_switch2_session(l) && l->donor_users[i-offset].recommended &&
                !(l->preview.donor == l->donors[i-offset] && (l->preview.native_memory_small || l->preview.services[0]))) {
                recommended_donor_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * (i - first), l->donor_names[i-offset],
                                      previous ? "Current game  ·  Selected donor" : "Current game", l->cursor == i);
                continue;
            }
            const char *subtitle = previous ? ui_label("Previously selected donor") : id;
            if (!automatic && (l->metadata.kind == 2 || l->metadata.kind == 3)) {
                if (iz_layered_switch2_session(l))
                    snprintf(detail, sizeof detail, "%s%s", previous ? "Selected donor  ·  " : "", id);
                else
                    snprintf(detail, sizeof detail, "%s  ·  %s", lfs_startup_user_label(l->donor_users[i - offset]),
                             previous ? "Selected donor" : id);
                subtitle = detail;
            }
            const char *mode_detail = l->nsz ? ui_label("Clear the saved donor") : ui_label("Choose this donor mode");
            if (iz_layered_switch2_session(l) && i == IZ_DONOR_AUTO)
                mode_detail = "Prefer the current game and check for startup logo conflicts";
            if (!l->nsz && l->metadata.kind == 2 && i == IZ_DONOR_CURRENT)
                mode_detail = "Use the Switch 2 title you opened BreRun from";
            game_menu_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * (i - first), automatic ? (l->nsz ? ui_label("Choose on next launch") : ui_label(choices[i])) : l->donor_names[i - offset],
                          automatic ? mode_detail : subtitle,
                          l->cursor == i, false);
        }
        if (l->donor_issue[0]) text(x, 875, l->donor_issue, GOLD, PANEL, FOOTER_TEXT, width);
        else if (iz_layered_donor_candidates(l)) layered_text(875, "BreRun checks compatibility when you start the game.", MUTED);
        else if (catalog) {
            const char *blocked = iz_layered_donor_block(l, l->cursor);
            const int selected = l->cursor == IZ_DONOR_CURRENT ? running : l->cursor - offset;
            const bool logo = selected >= 0 && selected < l->donor_count &&
                br_donor_logo_risk(l->preview.game_logo, l->donor_users[selected]);
            layered_text(875, blocked ? blocked : logo ? "If the logo stays on screen, try another donor." :
                l->donor_count + offset > 9 ?
                "Left / Right changes pages. Dimmed titles are unavailable." :
                "Dimmed titles are unavailable. Select a user at launch.", blocked || logo ? GOLD : MUTED);
        }
        else if (iz_layered_switch2_session(l)) layered_text(875, "Select a user just before launch. The save slot stays separate.", MUTED);
        else if (l->metadata.kind == 3) layered_text(875, "Switch 2 Editions are listed first, followed by 64-bit Switch 1 games.", MUTED);
        else if (l->metadata.kind == 2) layered_text(875, "The console decides whether to show the user picker.", MUTED);
        else if (launch && iz_layered_card_saves(l)) layered_text(875, "Account saves use the selected microSD slot when the module is active.", MUTED);
        return;
    }
    if (l->screen == IZ_LFS_CHOOSE_ARCHIVE || l->screen == IZ_LFS_CHOOSE_DIRECT) {
        text(x, GAME_MENU_CONTEXT_Y, "Select a game from this archive", TEAL, PANEL, FOOTER_TEXT, width);
        const int first = l->cursor / 9 * 9;
        for (int i = first; i < l->archive_count && i < first + 9; ++i) {
            char id[48];
            snprintf(id, sizeof(id), "%016llx", (unsigned long long)l->choices[i].title);
            game_menu_row(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * (i - first), l->choices[i].name[0] ? l->choices[i].name : id, id, l->cursor == i, false);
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
        game_menu_row(665, "Replace previous copy", ui_label("Remove the old copy after verifying the new one."),
                      l->replace_previous, false);
        game_menu_row(665 + GAME_MENU_ROW_STEP, "Keep both copies", "Prepare this game alongside the previous copy.",
                      !l->replace_previous, false);
        layered_text(823, "Replacement affects only the prepared files shown above.", MUTED);
        return;
    }
    if (l->screen != IZ_LFS_SETTINGS) {
        const char *title = "LayeredFS";
        unsigned color = TEAL;
        switch (l->screen) {
            case IZ_LFS_EXTRACT: title = l->nsz ? "Prepare game files?" : "Unpack this game?"; break;
            case IZ_LFS_ARCHIVE_RECOVERY: title = ui_label(l->nsz ? "Switch 1 preparation was interrupted" : "Archive preparation was interrupted"); break;
            case IZ_LFS_EXTRACTING: title = l->nsz && !l->extraction.total && !l->import_bytes && !l->nsz_cache[0] ?
                "Checking storage" : l->nsz ? "Preparing Switch 1 files" : "Unpacking on the SD card"; break;
            case IZ_LFS_CONFIRM_SAVE: title = "Prepare the donor's save allocation"; color = GOLD; break;
            case IZ_LFS_CONFIRM_BITS: title = "Donor's bitness could not be verified"; color = GOLD; break;
            case IZ_LFS_CONFIRM_ROUTE: title = "Account saves cannot use the selected microSD slot"; color = GOLD; break;
            case IZ_LFS_CONFIRM_SERVICES: title = "The donor lacks some services"; color = GOLD; break;
            case IZ_LFS_CONFIRM_IMPORT: title = ui_label("Copy or confirm the direct-loader save?"); break;
            case IZ_LFS_GAME_ERROR:
            case IZ_LFS_DONOR_ERROR: title = "Game could not start"; color = GOLD; break;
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
            layered_text(y + 216, l->nsz ?
                !l->nsz_cache[0] ? "First launch imports the game beside its archive. Preparation continues after the import." :
                l->reuse_romfs ? "BreRun will reuse the existing RomFS and prepare the game's ExeFS for the donor." :
                "The import has several RomFS parts. BreRun will join them into one image for LayeredFS." :
                "This archive is unpacked once. The original file stays on the card.", MUTED);
        } else if (l->screen == IZ_LFS_ARCHIVE_RECOVERY) {
            layered_text(333, l->archive_unfinished, MUTED);
            layered_text(420, ui_label(l->nsz ? "Keep the unfinished folder beside the prepared game and retry from the imported files." :
                "Keep the unfinished folder next to the game and retry from the original archive."), TEXT);
        } else if (l->screen == IZ_LFS_EXTRACTING) {
            text(x, 328, ui_label(l->extraction.stage), MUTED, PANEL, BODY_TEXT, width);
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
            } else if (l->extraction.done) {
                char amount[64], checked[128];
                bytes_label(amount, sizeof amount, l->extraction.done);
                snprintf(checked, sizeof checked, ui_label("Checked: %s"), amount);
                text(x, 400, checked, TEAL, PANEL, BODY_TEXT, width);
            }
        } else if (layered_donor_confirmation(l->screen) && !l->preview_ready) {
            layered_text(330, launch ? "Launch settings changed. Press A to check the donor again." :
                "Launch settings changed. Review them before starting again.", MUTED);
        } else if (l->screen == IZ_LFS_CONFIRM_ROUTE) {
            game_menu_row(322, l->preview.name, "Donor for this launch", false, false);
            layered_text(424, l->preview.save_reason[0] ? l->preview.save_reason : "The direct save module is unavailable.", GOLD);
            layered_text(620, ui_label("Using the donor once exchanges its system saves and requires recovery after play."), TEXT);
        } else if (l->screen == IZ_LFS_CONFIRM_SAVE) {
            char donor_id[24], available[100] = "Unavailable", needed[100];
            game_menu_row(322, layered_donor_name(l, donor_id), "Donor for this launch", false, false);
            if (l->preview.save_known)
                snprintf(available, sizeof available, "%llu KiB for save data / %llu KiB for the journal",
                         (unsigned long long)(l->preview.save >> 10), (unsigned long long)(l->preview.journal >> 10));
            game_menu_row(396, "Current allocation", available, false, false);
            snprintf(needed, sizeof needed, "%llu KiB for save data / %llu KiB for the journal",
                     (unsigned long long)(l->preview.need >> 10), (unsigned long long)(l->preview.need_journal >> 10));
            game_menu_row(470, l->preview.small == 2 ? "Fallback minimum" : "Required by this game", needed, false, false);
            layered_text(557, "BreRun backs up the donor's saves, increases the allocation if needed, and launches the game. The larger allocation stays after play.", MUTED);
        } else if (l->screen == IZ_LFS_DONOR_ERROR || l->screen == IZ_LFS_GAME_ERROR) {
            if (l->screen == IZ_LFS_DONOR_ERROR) {
                char donor_id[24];
                game_menu_row(322, layered_donor_name(l, donor_id), ui_label("Selected donor"), false, false);
            }
            const int error_y = l->screen == IZ_LFS_DONOR_ERROR ? 412 : 330;
            if (!strncmp(l->message, IZ_PATH_CONFIRMATION_LOST, sizeof IZ_PATH_CONFIRMATION_LOST - 1)) {
                char translated[sizeof l->message];
                snprintf(translated, sizeof translated, "%s%s", ui_label(IZ_PATH_CONFIRMATION_LOST),
                         l->message + sizeof IZ_PATH_CONFIRMATION_LOST - 1);
                layered_text(error_y, translated, GOLD);
            } else layered_text(error_y, ui_label(l->message), GOLD);
        } else if (l->screen == IZ_LFS_CONFIRM_IMPORT) {
            layered_text(330, ui_label("Copy the save for every console user into the selected LayeredFS slot. If a copy is already waiting for confirmation, verify it and finish writing to the card."), MUTED);
        } else layered_text(330, ui_label(l->message), color == GOLD ? GOLD : TEXT);
        if (b->layered_entry.name[0] && (l->screen == IZ_LFS_DONOR_ERROR ||
            l->screen == IZ_LFS_GAME_ERROR || l->screen == IZ_LFS_CONFIRM_ROUTE)) {
            const bool route = l->screen == IZ_LFS_CONFIRM_ROUTE;
            if (route && l->nsz && l->support.usable) layered_text(732, ui_label("L   Choose another donor"), TEAL);
            else if (l->screen == IZ_LFS_DONOR_ERROR) layered_text(732, ui_label("A   Choose another donor"), TEAL);
            if (route || l->path[0]) layered_text(773, route ? ui_label("R   Check active host and SD paths") : "R   Open LayeredFS log", TEAL);
            if (layered_error_can_play_direct(b))
                layered_text(696, "Direct loader uses a separate save slot and the same RomFS mods.", MUTED);
            if (l->id) layered_text(814, ui_label("ZL  Save slots and snapshot recovery"), TEAL);
            if (!route && l->support.usable && !l->preview.content_changed &&
                iz_layered_method(l) != IZ_LAYERED_DIRECT && l->folder[0])
                layered_text(855, ui_label("ZR  Retry without user mods once"), TEAL);
        }
        return;
    }

    text(x, GAME_MENU_CONTEXT_Y, iz_layered_kind(l), TEAL, PANEL, FOOTER_TEXT, width);
    const bool active = l->support.usable && (l->external.title || iz_layered_method(l) != IZ_LAYERED_DIRECT);
    const char *donor_modes[] = {"Automatic", "Current title", "Random compatible title", "Choose an installed title"};
    const char *start_modes[] = {"Automatic", "Direct loader", "LayeredFS"};
    char saved_data[128], donor[sizeof l->preview.name + sizeof "Automatic  ·  Logo may stall  ·  "], graphics[72];
    if (l->settings.gpu_mib && !iz_gpu_override_available(&l->support))
        snprintf(graphics, sizeof graphics, "%u MiB · Host unavailable · A for Auto", l->settings.gpu_mib);
    else if (l->settings.gpu_mib) snprintf(graphics, sizeof graphics, "Fixed at %u MiB", l->settings.gpu_mib);
    else snprintf(graphics, sizeof graphics, "Auto · Uses the game's requirements");
    layered_save_summary(l, saved_data, sizeof saved_data);
    const bool standin = iz_layered_standin_on(l);
    if (!l->support.usable)
        snprintf(donor, sizeof(donor), "LayeredFS unavailable · A for details");
    else if (!active)
        snprintf(donor, sizeof(donor), "Requires the LayeredFS launch method");
    else if (!l->folder[0] && !l->nsz && !l->external.title)
        snprintf(donor, sizeof(donor), "%s", l->archive ? "A to prepare game" : "Game files required · A for details");
    else if (iz_layered_prefer_running(l))
        snprintf(donor, sizeof donor, "Automatic  ·  %s%s",
                 br_donor_logo_risk(l->preview.game_logo, l->preview.startup_user) ? "Logo may stall  ·  " : "",
                 *l->preview.name ? l->preview.name : "Prefer the current game");
    else if (l->preview.name[0])
        snprintf(donor, sizeof(donor), "%s: %.*s", donor_modes[l->settings.mode], 170, l->preview.name);
    else if (l->settings.mode == IZ_DONOR_TITLE && l->settings.donor && l->prepared_switch2) {
        char id[24];
        snprintf(donor, sizeof donor, "%s", layered_donor_name(l, id));
    } else if (l->settings.mode == IZ_DONOR_TITLE && l->settings.donor)
        snprintf(donor, sizeof(donor), "%s: %016llx", donor_modes[l->settings.mode], (unsigned long long)l->settings.donor);
    else snprintf(donor, sizeof(donor), "%s", l->nsz ? "Choose on next launch" : donor_modes[l->settings.mode]);
    const struct { const char *label, *value; } options[IZ_LAYERED_ROWS] = {
        [IZ_LAYERED_START_ROW] = {"Start", active ? (l->folder[0] ? "Start through LayeredFS" : "Prepare the game for LayeredFS") :
            (l->direct ? "Start with the direct loader" : "LayeredFS is required")},
        [IZ_LAYERED_METHOD_ROW] = {"Launch method", start_modes[l->settings.method]},
        [IZ_LAYERED_DONOR_ROW] = {"Donor", donor},
        [IZ_LAYERED_SAVED_DATA_ROW] = {"Saved data", saved_data},
        [IZ_LAYERED_MODS_ROW] = {"Mods", "Choose RomFS folders for LayeredFS"},
        [IZ_LAYERED_PATCHES_ROW] = {"Patch compatibility", "Check existing IPS packages against game Build IDs"},
        [IZ_LAYERED_KEEP_ROW] = {"Keep prepared copy", !l->id ? "Available after the first import" :
            l->keep_prepared ? "Protected from automatic cleanup" : "Can be cleared when preparing another game"},
        [IZ_LAYERED_ASK_ROW] = {"Show this screen before launch", l->settings.ask ? "On" : "Off"},
        [IZ_LAYERED_STANDIN_ROW] = {l->metadata.kind == 4 ? "In-game menu" : "Service stand-in",
            l->metadata.kind == 4 ? (l->settings.overlay32 ? "On · Hold + and − together · Session settings" : "Off · 32-bit overlay") :
            standin ? "On  ·  If the game closes at startup, try Off" : "Off"},
        [IZ_LAYERED_SELF_ROW] = {"Allow its installed copy", l->settings.self ? "On" : "Off"},
        [IZ_LAYERED_ROMFS_ROW] = {"Whole RomFS", l->settings.whole ? "On (requires host support for full images)" : "Off"},
        [IZ_LAYERED_GPU_ROW] = {"Graphics memory (advanced)", graphics},
        [IZ_LAYERED_NGC_ROW] = {"Name-filter SDK", l->settings.ngc ? "On, if the game's folder has ngc-sdk.nso" : "Off"},
    };
    enum { visible_rows = 9 };
    static const IzMenuIcon icons[IZ_LAYERED_ROWS] = {
        [IZ_LAYERED_START_ROW] = MENU_ICON_ROCKET, [IZ_LAYERED_METHOD_ROW] = MENU_ICON_SETTINGS_2,
        [IZ_LAYERED_DONOR_ROW] = MENU_ICON_GAMEPAD_2, [IZ_LAYERED_SAVED_DATA_ROW] = MENU_ICON_SAVE,
        [IZ_LAYERED_MODS_ROW] = MENU_ICON_PUZZLE,
        [IZ_LAYERED_PATCHES_ROW] = MENU_ICON_CPU, [IZ_LAYERED_KEEP_ROW] = MENU_ICON_COPY,
        [IZ_LAYERED_ASK_ROW] = MENU_ICON_LIST_CHECKS, [IZ_LAYERED_STANDIN_ROW] = MENU_ICON_CPU,
        [IZ_LAYERED_SELF_ROW] = MENU_ICON_GAMEPAD_2,
        [IZ_LAYERED_ROMFS_ROW] = MENU_ICON_PACKAGE_OPEN, [IZ_LAYERED_GPU_ROW] = MENU_ICON_MEMORY_STICK, [IZ_LAYERED_NGC_ROW] = MENU_ICON_FILE_SEARCH,
    };
    int first = l->cursor, visible = 1;
    while (first > 0 && visible < visible_rows) {
        --first;
        if (iz_layered_row_visible(l, first)) ++visible;
    }
    int y = GAME_MENU_BODY_Y, rows = 0;
    for (int i = first; i < IZ_LAYERED_ROWS && rows < visible_rows; ++i) {
        if (!iz_layered_row_visible(l, i)) continue;
        const bool toggle = i == IZ_LAYERED_KEEP_ROW || i == IZ_LAYERED_ASK_ROW ||
            i == IZ_LAYERED_SELF_ROW || i == IZ_LAYERED_STANDIN_ROW || i == IZ_LAYERED_ROMFS_ROW ||
            i == IZ_LAYERED_NGC_ROW || i == IZ_LAYERED_METHOD_ROW;
        if ((i == IZ_LAYERED_METHOD_ROW && iz_layered_switch2_session(l) && active) ||
            (i == IZ_LAYERED_STANDIN_ROW && l->metadata.kind == 4) || i == IZ_LAYERED_GPU_ROW)
            experimental_row(y,options[i].label,options[i].value,l->cursor == i,icons[i]);
        else game_menu_icon_row_with_action(y, ui_label(options[i].label), options[i].value,
                                            l->cursor == i, false, icons[i],!toggle);
        y += GAME_MENU_ROW_STEP;
        ++rows;
    }
    int total_rows = 0, skipped_rows = 0;
    for (int i = 0; i < IZ_LAYERED_ROWS; ++i) {
        if (!iz_layered_row_visible(l, i)) continue;
        ++total_rows;
        if (i < first) ++skipped_rows;
    }
    if (total_rows > visible_rows) {
        const int track = visible_rows * GAME_MENU_ROW_STEP, thumb = track * visible_rows / total_rows;
        rounded_panel(1418, GAME_MENU_BODY_Y, 4, track, 2, OUTLINE, OUTLINE);
        rounded_panel(1418, GAME_MENU_BODY_Y + (track - thumb) * skipped_rows / (total_rows - visible_rows),
                      4, thumb, 2, TEAL, TEAL);
    }

    const char *warning = !l->support.usable ? l->support.why :
        !active ? NULL : l->preview.why[0] ? ui_label(l->preview.why) :
        l->preview.card_out ? "The donor's game card is not inserted." :
        l->preview.bits_unknown ? "The donor's 32-bit compatibility could not be verified." :
        l->preview.native_memory_small ? "The donor has a smaller native stack or system memory reserve than this game requests." :
        br_logo_risk(l->preview.game_logo, l->preview.startup_user.logo) ? BR_LOGO_TIP :
        l->preview.services[0] ? "The donor may deny services used by this game." :
        l->metadata.kind == 2 && l->preview.donor && !l->preview.self && !l->preview.bits ?
            "Donor settings unknown. Try opening BreRun from the donor and select Current title." :
        l->preview.sdsaves && l->metadata.kind == 2 ? "User profiles and shared device data use the selected microSD slot." :
        l->preview.sdsaves ? "Account saves use microSD. Other saved data can use the donor's storage." :
        l->preview.self ? l->settings.self_slot ? ui_label("Self slot selected. Close the game and reopen BreRun to restore the installed copy.") :
            "This game will use its own system save." :
        l->preview_ready && l->preview.donor && iz_layered_card_saves(l) ? "Direct SD saves are unavailable for this launch. The donor save route will be used." :
        l->preview.small ? "BreRun will check the donor's save allocation before launch." :
        l->folder[0] && (!iz_layered_card_saves(l) || l->preview_ready) ? ui_label("Donor saves are backed up. Close the game and reopen BreRun to restore them.") : NULL;
    if (warning && *warning) layered_text(y + GAME_MENU_SECTION_GAP, warning, GOLD);
    if (active && l->preview_ready && l->preview.sdsaves && l->slot[0]) {
        char location[320];
        snprintf(location, sizeof location, "%s/<profile UID>", l->slot);
        layered_text(y + GAME_MENU_SECTION_GAP + 72, location, MUTED);
    }
}
