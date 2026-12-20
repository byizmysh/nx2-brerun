// SPDX-License-Identifier: GPL-2.0-only
// Only intercept exit actions on editors. Selectors, progress and recovery
// retain their own back navigation.
static bool layered_editor_input(Browser *b,u64 keys) {
    IzLayeredSession *l=&b->layered;
    const bool slots=l->screen==IZ_LFS_SAVED_DATA;
    const bool defaults=l->screen==IZ_LFS_DEFAULTS;
    if (!keys || (!slots && !defaults && l->screen!=IZ_LFS_SETTINGS)) return false;
    IzLayeredEdits *edit=&l->edits;
    IzSettingsDraft *start=slots ? &edit->saves : defaults ? &edit->defaults : &edit->launch;
    IzLayeredSettings *settings=defaults ? &l->defaults : &l->settings;
    if (!start->active) *start=(IzSettingsDraft){*settings,l->automatic_slot_from,l->keep_prepared,true};
    IzEditExit to=edit->pending;
    bool save=false;
    if (to) {
        if (keys & HidNpadButton_B) {
            edit->pending=IZ_EDIT_NONE;
            edit->failed=edit->discard=false;
            return true;
        }
        if (keys & grid_up) edit->discard=false;
        else if (keys & grid_down) edit->discard=true;
        if (keys!=HidNpadButton_A) return true;
        save=!edit->discard;
    } else {
        if (keys & HidNpadButton_B) to=IZ_EDIT_BACK;
        else if (keys==HidNpadButton_X) { save=true; to=IZ_EDIT_BACK; }
        else if (keys==HidNpadButton_R && slots && b->game_option==GAME_OPTION_SAVES &&
                 b->layered_parent==DIALOG_OPTIONS && !b->layered_options.active) to=IZ_EDIT_SAVES;
        else if (keys==HidNpadButton_Y && b->layered_entry.name[0] &&
                 (b->layered_parent!=DIALOG_OPTIONS || b->layered_options.active)) {
            if (l->history_count && (slots || defaults)) return true;
            to=IZ_EDIT_OPTIONS;
        } else return false;
        if (!save && iz_edit_dirty(l)) {
            edit->pending=to;
            edit->failed=edit->discard=false;
            return true;
        }
    }
    if (save) {
        const bool ok=defaults ? l->settings_root[0] && iz_layered_settings_write(l->settings_root,settings) :
                                 save_layered_options(b);
        if (!ok) {
            edit->pending=to;
            edit->failed=true;
            return true;
        }
        // Both game pages write the same record.
        if (!defaults) edit->launch.active=edit->saves.active=false;
    } else if (edit->discard) {
        *settings=start->settings;
        if (!defaults) {
            l->automatic_slot_from=start->automatic_slot_from;
            l->keep_prepared=start->keep_prepared;
            layered_settings_changed(l);
        }
    }
    start->active=false;
    edit->pending=IZ_EDIT_NONE;
    edit->discard=edit->failed=false;
    if (to==IZ_EDIT_SAVES) open_saves(b);
    else if (to==IZ_EDIT_OPTIONS) {
        if (b->layered_options.active) close_layered_options_editor(b);
        else open_layered_game_options(b);
    } else layered_back(b);
    return true;
}
