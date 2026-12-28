static bool storage_cancelled(void *ctx) {
    return atomic_load(&((Browser *)ctx)->storage_cancel);
}

static void storage_measure(Browser *b) {
    b->storage_import[0] = 0;
    uint64_t id = 0;
    if (b->options_game.switch1 && b->storage_source[0] &&
        (!iz_switch1_import_member(b->storage_source, b->options_game.collection ? b->options_game.title_id : 0,
                                      b->storage_import, &id, NULL) ||
         id != (b->options_game.title_id & ~UINT64_C(0xfff)))) b->storage_import[0] = 0;
    b->storage_pending = false;
    struct stat st;
    if (b->storage_import[0] && iz_layered_switch_kit_location(b->storage_import,id,b->storage_target)) {
        b->storage_pending = iz_storage_cleanup_pending(b->storage_target,id);
        if (!b->storage_pending && (lstat(b->storage_target,&st) || !S_ISDIR(st.st_mode))) b->storage_target[0] = 0;
    } else b->storage_target[0] = 0;
    iz_storage_measure(b->storage_app, b->options_game.title_id, b->options_game.switch1,
                       b->storage_source, b->storage_import, &b->storage, storage_cancelled, b);
}

static void open_storage(Browser *b) {
    b->storage_review=NULL;
    if (b->options_from_layered) snprintf(b->storage_source, sizeof b->storage_source, "%s", b->layered.path);
    else if (!join_path(b->storage_source, view_path(b), b->options_game.name)) b->storage_source[0] = 0;
    b->storage_import[0] = b->storage_target[0] = 0;
    b->storage_check = (IzKitCheck){0};
    b->storage_confirm = b->storage_pending = false;
    b->storage_scan = true;
    b->dialog = DIALOG_STORAGE;
}

static bool update_storage(Browser *b, const char *self, u64 keys) {
    if (b->storage_verifying) return storage_worker_update(b, keys);
    if (b->storage_scan) {
        if (keys & HidNpadButton_B) {
            b->storage_scan = false;
            b->dialog = DIALOG_OPTIONS;
            return true;
        }
        b->storage_app = self;
        b->storage_action = STORAGE_SCAN;
        storage_begin_worker(b);
        return true;
    }
    if (b->storage_confirm) {
        if (keys & HidNpadButton_B) b->storage_confirm = false;
        else if (keys & HidNpadButton_A) {
            b->storage_confirm = false;
            storage_begin_worker(b);
        } else return false;
        return true;
    }
    if (keys & HidNpadButton_B) b->dialog = DIALOG_OPTIONS;
    else if (keys & HidNpadButton_X) b->storage_scan = true;
    else if ((keys & HidNpadButton_Y) && b->storage_target[0] && !b->storage_pending) {
        b->storage_action = STORAGE_VERIFY;
        storage_begin_worker(b);
    } else if (b->storage_target[0] && ((keys & HidNpadButton_R) || ((keys & HidNpadButton_ZL) && b->storage_pending))) {
        b->storage_action = (keys & HidNpadButton_ZL) ? STORAGE_UNDO : STORAGE_CLEAN;
        b->storage_confirm = true;
    }
    else return false;
    return true;
}
