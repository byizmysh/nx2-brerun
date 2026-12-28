static void draw_storage(const Browser *b) {
    static const char *const labels[IZ_STORAGE_GROUPS] = {
        "Selected game files", "Update archives", "DLC archives", "Import used for preparation", "Prepared copies", "Mods and mod sets",
        "Current save files", "Save backups and snapshots", "Portable save exports", "Game cache"
    };
    game_menu_page("SD card storage", display_name(&b->options_game), MENU_ICON_HARD_DRIVE);
    if (b->storage_scan) {
        text(GAME_MENU_X,GAME_MENU_BODY_Y,b->storage_review ? "Checking files…" :
             "Measuring files on the SD card…",GOLD,PANEL,BODY_TEXT,GAME_MENU_WIDTH);
        return;
    }
    if (b->storage_confirm) {
        text(524, 280, b->storage_action == STORAGE_UNDO ? "Restore the intact prepared copy?" :
             b->storage_pending ? "Resume removing the verified copy?" : "Free this prepared copy's space?", GOLD, PANEL, BODY_TEXT, 872);
        text(524, 363, b->storage_action == STORAGE_UNDO ? "BreRun checks the parked files before returning them." :
             "BreRun compares the copy with the original import before removal.", TEXT, PANEL, FOOTER_TEXT, 872);
        text(524, 424, "You can prepare the game again from its import. Saved progress stays on the card.", MUTED, PANEL, FOOTER_TEXT, 872);
        return;
    }
    if (b->storage_verifying) {
        char size[48], line[96];
        bytes_label(size, sizeof size, b->storage_shown);
        const char *job = b->storage_action == STORAGE_VERIFY ? "Checking prepared files" :
                          b->storage_action == STORAGE_UNDO ? "Restoring the parked copy" : "Checking and freeing prepared files";
        snprintf(line, sizeof line, "%s / %s read", job, size);
        text(524, 280, line, GOLD, PANEL, BODY_TEXT, 872);
        return;
    }
    static const IzMenuIcon icons[IZ_STORAGE_GROUPS] = {
        MENU_ICON_FILES, MENU_ICON_DOWNLOAD, MENU_ICON_FILES, MENU_ICON_DOWNLOAD, MENU_ICON_COPY, MENU_ICON_PUZZLE,
        MENU_ICON_SAVE, MENU_ICON_ARCHIVE, MENU_ICON_FOLDER_OPEN, MENU_ICON_HARD_DRIVE
    };
    char size[48], line[128];
    bytes_label(size, sizeof size, b->storage.available);
    snprintf(line, sizeof line, "Free space  ·  %s", b->storage.free_known ? size : "unavailable");
    game_menu_context("Space used",TEAL,line);
    for (size_t i = 0; i < IZ_STORAGE_GROUPS; ++i) {
        const IzStorageUsage *u = &b->storage.groups[i];
        char size[48], line[144];
        bytes_label(size, sizeof size, u->bytes);
        snprintf(line, sizeof line, "%s / %llu files%s", size, (unsigned long long)u->files,
                 u->incomplete ? " / incomplete measurement" : "");
        game_menu_icon_row_with_action(GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * i, ui_label(labels[i]), line, false, false, icons[i], false);
    }
    const int summary_y = GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP * IZ_STORAGE_GROUPS + GAME_MENU_GROUP_GAP;
    if (b->storage_check.message[0])
        menu_message(GAME_MENU_X,summary_y,GAME_MENU_WIDTH,2,
                     b->storage_check.message,b->storage_check.verified ? TEAL : GOLD);
    else menu_message(GAME_MENU_X,summary_y,GAME_MENU_WIDTH,2,
        "Updates and DLC inside the game image count toward the image size.",MUTED);
}
