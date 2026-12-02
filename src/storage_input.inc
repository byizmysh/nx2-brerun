static void open_storage(Browser *b) {
    if (b->options_from_layered) snprintf(b->storage_source, sizeof b->storage_source, "%s", b->layered.path);
    else if (!join_path(b->storage_source, view_path(b), b->options_game.name)) b->storage_source[0] = 0;
    b->storage_import[0] = 0;
    b->storage_scan = true;
    b->dialog = DIALOG_STORAGE;
}

static bool update_storage(Browser *b, const char *self, u64 keys) {
    if (b->storage_scan) {
        b->storage_import[0] = 0;
        uint64_t id;
        if (b->options_game.switch1 && b->storage_source[0] &&
            (!iz_switch1_import(b->storage_source, b->storage_import, &id) ||
             id != (b->options_game.title_id & ~UINT64_C(0xfff)))) b->storage_import[0] = 0;
        iz_storage_inspect(self, b->options_game.title_id, b->options_game.switch1,
                           b->storage_source, b->storage_import, &b->storage);
        b->storage_scan = false;
        return true;
    }
    if (keys & HidNpadButton_B) b->dialog = DIALOG_OPTIONS;
    else if (keys & HidNpadButton_X) b->storage_scan = true;
    else return false;
    return true;
}
