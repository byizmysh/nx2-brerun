// SPDX-License-Identifier: GPL-2.0-only
static bool slot_action_input(Browser *b, u64 keys) {
    SaveSlotRemoval *r = &b->slot_removal;
    if (r->phase != SLOT_IDLE) {
        if (slot_job_pending(r)) return false;
        if (keys & HidNpadButton_B) {
            *r = (SaveSlotRemoval){0};
            return true;
        }
        if (r->phase != SLOT_CONFIRM || keys != HidNpadButton_A) return false;
        r->phase = SLOT_DELETE;
        return true;
    }
    if (keys != HidNpadButton_Minus || b->switch_saves_loading || b->slot_reader) return false;
    SaveSlotRemoval choice = {.phase=SLOT_CHECK, .title=b->options_game.title_id};
    if (b->dialog == DIALOG_LAYERED) {
        const IzLayeredSession *l = &b->layered;
        if (l->screen != IZ_LFS_SAVED_DATA || l->edits.pending) return false;
        choice.number = l->cursor == IZ_LAYERED_SLOT_ROW ? iz_layered_effective_slot(l) :
                        l->cursor == IZ_LAYERED_SELF_SLOT_ROW ? l->settings.self_slot : 0;
        choice.title = l->id;
        if (!choice.number || !iz_game_slot_path(l->data, choice.number, choice.path, sizeof choice.path)) return false;
    } else {
        const char *path = NULL;
        if (b->dialog == DIALOG_SWITCH_SAVES && b->switch_save_cursor < b->switch_save_count)
            path = b->switch_saves[b->switch_save_cursor].path;
        else if (b->dialog == DIALOG_DIRECT_SLOT) {
            char suffix[32];
            snprintf(suffix,sizeof suffix,"/saves/direct/slot-%u",b->direct_cursor);
            for (size_t i = 0; i < b->switch_save_count; ++i)
                if (strstr(b->switch_saves[i].path,suffix)) { path = b->switch_saves[i].path; break; }
        }
        const char *leaf = path ? strrchr(path, '/') : NULL;
        if (!leaf || !(choice.number = iz_game_slot_number(leaf+1))) return false;
        choice.direct = strstr(path, "/saves/direct/") != NULL;
        if (b->dialog == DIALOG_DIRECT_SLOT && (!choice.direct || choice.number != b->direct_cursor)) return false;
        strcpy(choice.path, path);
    }
    *r = choice;
    notice(b, NULL);
    return true;
}
