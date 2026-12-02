static void draw_storage(const Browser *b) {
    static const char *const labels[IZ_STORAGE_GROUPS] = {
        "Selected game files", "Import used for preparation", "Prepared copies", "Mods and mod sets",
        "Current save files", "Save backups and snapshots", "Portable save exports"
    };
    rounded_panel(464, 73, 992, 878, 24, PANEL, 0x111a2a);
    text(524, 100, ui_label("SD card storage"), TEXT, PANEL, TITLE_TEXT, 872);
    text(524, 172, display_name(&b->options_game), MUTED, PANEL, BODY_TEXT, 872);
    if (b->storage_scan) { text(524, 278, "Measuring files on the SD card...", GOLD, PANEL, BODY_TEXT, 872); return; }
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
    for (size_t i = 0; i < IZ_STORAGE_GROUPS; ++i) {
        const IzStorageUsage *u = &b->storage.groups[i];
        char size[48], line[144];
        bytes_label(size, sizeof size, u->bytes);
        snprintf(line, sizeof line, "%s / %llu files%s", size, (unsigned long long)u->files,
                 u->incomplete ? " / incomplete measurement" : "");
        game_menu_row(226 + 63 * i, ui_label(labels[i]), line, false, false);
    }
    char size[48], line[128];
    bytes_label(size, sizeof size, b->storage.available);
    snprintf(line, sizeof line, "Free space on the card: %s", b->storage.free_known ? size : "unavailable");
    text(524, 697, line, TEAL, PANEL, BODY_TEXT, 872);
    if (b->storage_check.message[0]) text(524, 760, b->storage_check.message,
                                          b->storage_check.verified ? TEAL : GOLD, PANEL, FOOTER_TEXT, 872);
}
