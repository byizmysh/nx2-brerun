static bool queue_direct(Browser *b, const char *self, const char *path, uint64_t title) {
    IzLaunchError *error = &b->launch_error;
    *error = (IzLaunchError){.title = title};
    snprintf(error->path, sizeof(error->path), "%s", path);
    if (iz_queue_game(self, path, title, error)) {
        b->exit_requested = true;
        return true;
    }
    iz_log_launch_error(self, error);
    b->dialog = DIALOG_LAUNCH_ERROR;
    return false;
}

static void layered_note(IzLayeredSession *l, const char *message) {
    snprintf(l->message, sizeof(l->message), "%s", message);
    l->screen = IZ_LFS_MESSAGE;
}

static void layered_request_start(Browser *b, const char *self) {
    IzLayeredSession *l = &b->layered;
    if (l->settings.method == IZ_LAYERED_DIRECT ||
        (!l->support.usable && l->settings.method == IZ_LAYERED_AUTO)) {
        if (l->direct) queue_direct(b, self, l->path, l->id);
        else layered_note(l, l->support.usable ? "This game needs LayeredFS." : l->support.why);
        return;
    }
    if (!l->support.usable) {
        layered_note(l, l->support.why);
    } else if (l->archive && !l->archive_title && !l->folder[0]) {
        l->archive_count = iz_layered_archive_games(l->path, l->keys, l->choices, IZ_LAYERED_ARCHIVE_TITLES,
                                                   l->message, sizeof(l->message));
        l->cursor = 0;
        if (l->archive_count < 1) l->screen = IZ_LFS_MESSAGE;
        else if (l->archive_count == 1) iz_layered_choose_archive(l, self);
        else l->screen = IZ_LFS_CHOOSE_ARCHIVE;
    } else if (l->nup && !l->folder[0]) {
        if (!l->id) {
            layered_note(l, "The NUP does not have a readable title ID. Try the direct loader.");
            return;
        }
        l->screen = iz_layered_can_unpack(l->path, true, &l->unpack_bytes, l->message, sizeof(l->message)) ?
            IZ_LFS_EXTRACT : IZ_LFS_MESSAGE;
    } else if (!l->folder[0]) {
        if (l->direct && l->settings.method == IZ_LAYERED_AUTO) queue_direct(b, self, l->path, l->id);
        else layered_note(l, "LayeredFS needs a single romfs.bin or a romfs folder and the original ExeFS.");
    } else if (!l->preview.donor) {
        layered_note(l, l->preview.why[0] ? l->preview.why : "No compatible installed donor was found.");
    } else if (l->preview.bits_unknown && !l->bits_ok) {
        snprintf(l->message, sizeof(l->message),
                 "%s could not be verified as 32-bit. If it is 64-bit, this launch will fail. Press A to review this choice again.", l->preview.name);
        l->warning = 0;
        l->screen = IZ_LFS_CONFIRM_BITS;
    } else if (l->preview.services[0] && !l->services_ok) {
        snprintf(l->message, sizeof(l->message), "The game may fail on %.160s when it uses: %.350s. Continue with this donor?",
                 l->preview.name, l->preview.services);
        l->screen = IZ_LFS_CONFIRM_SERVICES;
    } else if (l->preview.small && !l->save_ok) {
        snprintf(l->message, sizeof(l->message),
                 "%s. Donor: %.140s. Available %llu KiB, journal %llu KiB. Game needs %llu KiB, journal %llu KiB. Y offers to enlarge it.",
                 l->preview.small == 2 ? "The game's save size is unknown" : "The donor's save may be too small",
                 l->preview.name, (unsigned long long)(l->preview.save >> 10), (unsigned long long)(l->preview.journal >> 10),
                 (unsigned long long)(l->preview.need >> 10), (unsigned long long)(l->preview.need_journal >> 10));
        l->screen = IZ_LFS_CONFIRM_SAVE;
    } else {
        l->screen = IZ_LFS_START;
    }
}

static void open_layered(Browser *b, const char *self, const char *path, const Entry *entry, bool settings_only) {
    IzLayeredSession *l = &b->layered;
    iz_layered_open(l, self, path, display_name(entry), entry->title_id,
                    entry->nup, entry->archive, !entry->layered_only && !entry->needs_exefs);
    l->settings_only = settings_only;
    b->dialog = DIALOG_LAYERED;
    if (!settings_only && (!l->settings.ask || l->settings.method == IZ_LAYERED_DIRECT ||
        (!l->support.usable && l->direct && l->settings.method == IZ_LAYERED_AUTO) ||
        (l->direct && !l->nup && !l->folder[0] && l->settings.method == IZ_LAYERED_AUTO))) {
        layered_request_start(b, self);
    }
}

static void open_duplicates(Browser *b) {
    free(b->duplicates);
    b->duplicates = b->count ? calloc(b->count, sizeof(*b->duplicates)) : NULL;
    b->duplicate_count = b->duplicate_cursor = b->duplicate_marked = 0;
    if (b->count && !b->duplicates) {
        layered_note(&b->layered, "Could not allocate the duplicate list.");
        return;
    }
    for (size_t i = 0; b->view == VIEW_LIBRARY && i < b->count; ++i) {
        const Entry *e = &b->items[i];
        if (e->nup && !e->incomplete && iz_layered_duplicate(e->title_id, e->display_version))
            b->duplicates[b->duplicate_count++].entry = i;
    }
    b->layered.screen = IZ_LFS_DUPLICATES;
}

static void delete_duplicates(Browser *b) {
    size_t deleted = 0, failed = 0;
    for (size_t i = 0; i < b->duplicate_count; ++i) {
        if (!b->duplicates[i].marked) continue;
        const Entry *e = &b->items[b->duplicates[i].entry];
        char path[512];
        NupPreview preview;
        unsigned removed = 0;
        if (join_path(path, sd_root, e->name) && iz_probe_nup(path, &preview) &&
            !preview.incomplete && preview.package_version == e->package_version &&
            iz_layered_duplicate(preview.title_id, preview.display_version) &&
            iz_delete_game_image(path, false, e->bytes, e->title_id, &removed)) ++deleted;
        else ++failed;
    }
    b->transfer_refresh = true;
    b->layered.screen = IZ_LFS_MESSAGE;
    b->layered.cursor = IZ_LAYERED_START_ROW;
    snprintf(b->layered.message, sizeof(b->layered.message),
             "Removed %zu original NUP(s). Failed or changed: %zu. Extracted folders and saves were kept.", deleted, failed);
}

static void layered_pick_donor(Browser *b, const char *self) {
    IzLayeredSession *l = &b->layered;
    if (!l->support.usable) {
        layered_note(l, l->support.why);
        return;
    }
    if (l->settings.method == IZ_LAYERED_DIRECT) {
        layered_note(l, "Set Launch method to Automatic or LayeredFS to choose a donor.");
        return;
    }
    if (!l->folder[0]) {
        if (l->nup || l->archive) layered_request_start(b, self);
        else layered_note(l, "Choosing a donor requires the original ExeFS and a single romfs.bin or a romfs folder.");
        return;
    }
    l->donor_count = lfs_titles(l->metadata.kind, l->metadata.aspace, l->id, l->settings.self,
                                l->donors, l->donor_names, IZ_LAYERED_CHOICES);
    if (l->donor_count < 1) {
        layered_note(l, l->donor_count < 0 ? "BreRun could not read the console's installed titles." :
                     l->preview.why[0] ? l->preview.why : "No compatible installed donor was found.");
        return;
    }
    l->cursor = l->settings.mode < IZ_DONOR_TITLE ? l->settings.mode : 0;
    for (int i = 0; l->settings.mode == IZ_DONOR_TITLE && i < l->donor_count; ++i)
        if (l->donors[i] == l->settings.donor) l->cursor = i + IZ_DONOR_TITLE;
    l->screen = IZ_LFS_CHOOSE_DONOR;
}

static void layered_settings_input(Browser *b, const char *self, u64 keys) {
    IzLayeredSession *l = &b->layered;
    if (keys & grid_up) {
        if (l->cursor > 0) --l->cursor;
        return;
    }
    if (keys & grid_down) {
        if (l->cursor + 1 < IZ_LAYERED_ROWS) ++l->cursor;
        return;
    }
    if (keys & HidNpadButton_L) {
        iz_layered_settings_read(l->settings_root, &l->defaults);
        l->cursor = 0;
        l->screen = IZ_LFS_DEFAULTS;
        return;
    }
    if (keys & HidNpadButton_X) {
        if (l->data[0] && iz_layered_settings_write(l->data, &l->settings))
            layered_note(l, "Launch settings saved.");
        else layered_note(l, "Could not save settings. The game's title must be known first.");
        return;
    }
    const int step = keys & (HidNpadButton_Left | HidNpadButton_StickLLeft) ? -1 :
        keys & (HidNpadButton_Right | HidNpadButton_StickLRight | HidNpadButton_A) ? 1 : 0;
    if (!step) return;
    IzLayeredSettings *s = &l->settings;
    switch (l->cursor) {
        case 0: s->method = (s->method + step + 3) % 3; break;
        case 1:
            if (keys & HidNpadButton_A) layered_pick_donor(b, self);
            return;
        case 2: s->slot = (s->slot + step + 8) % 9 + 1; break;
        case 3: s->self = !s->self; break;
        case 4: s->self_slot = (s->self_slot + step + 10) % 10; break;
        case 5: s->whole = !s->whole; break;
        case 6: s->ask = !s->ask; break;
        case 7: s->ngc = !s->ngc; break;
        case IZ_LAYERED_IMPORT_ROW:
            if (keys & HidNpadButton_A) l->screen = IZ_LFS_CONFIRM_IMPORT;
            return;
        case IZ_LAYERED_START_ROW:
            if (!(keys & HidNpadButton_A)) return;
            if (l->data[0] && !iz_layered_settings_write(l->data, s)) {
                layered_note(l, "Could not save the launch settings.");
                return;
            }
            layered_request_start(b, self);
            return;
    }
    l->bits_ok = l->save_ok = l->services_ok = false;
    if (l->cursor != 6) iz_layered_preview(l);
}

static bool update_layered(Browser *b, const char *self, u64 keys) {
    IzLayeredSession *l = &b->layered;
    if (l->screen == IZ_LFS_EXTRACTING) {
        if (keys & HidNpadButton_B) iz_layered_cancel();
        IzLayeredProgress before = l->extraction;
        iz_layered_poll(&l->extraction);
        if (l->extraction.finished) {
            appletSetAutoSleepDisabled(false);
            iz_layered_clear();
            iz_layered_finish_unpack(l, self);
            b->transfer_refresh = true;
            return true;
        }
        return before.done != l->extraction.done || strcmp(before.stage, l->extraction.stage);
    }
    if (l->screen == IZ_LFS_START) {
        const int result = iz_layered_start(l);
        if (result == 0) {
            b->layered_exit = b->exit_requested = true;
        } else if (result == 2) {
            l->screen = IZ_LFS_CONFIRM_SAVE;
        } else if (result == 3) {
            l->warning = 0;
            l->screen = IZ_LFS_CONFIRM_BITS;
        } else if (result == 4) {
            l->screen = IZ_LFS_CONFIRM_SERVICES;
        } else l->screen = IZ_LFS_MESSAGE;
        return true;
    }
    if (keys & HidNpadButton_B) {
        if (l->screen == IZ_LFS_DUPLICATES) {
            l->screen = IZ_LFS_DEFAULTS;
        } else if (l->screen == IZ_LFS_CONFIRM_DUPLICATES || l->screen == IZ_LFS_DELETE_DUPLICATES) {
            l->screen = IZ_LFS_DUPLICATES;
        } else if (l->screen == IZ_LFS_DEFAULTS) {
            l->cursor = IZ_LAYERED_ROWS - 1;
            l->screen = IZ_LFS_SETTINGS;
        } else if (l->screen == IZ_LFS_CHOOSE_DONOR) {
            l->cursor = 1;
            l->screen = IZ_LFS_SETTINGS;
        } else if (l->screen == IZ_LFS_SETTINGS) b->dialog = l->settings_only ? DIALOG_OPTIONS : DIALOG_NONE;
        else if (l->screen == IZ_LFS_ENLARGE) l->screen = IZ_LFS_CONFIRM_SAVE;
        else {
            if (l->screen == IZ_LFS_CHOOSE_ARCHIVE) l->cursor = IZ_LAYERED_ROWS - 1;
            l->screen = IZ_LFS_SETTINGS;
        }
        return true;
    }
    if (!keys) return false;
    const bool accept = keys & HidNpadButton_A;
    switch (l->screen) {
        case IZ_LFS_SETTINGS:
            layered_settings_input(b, self, keys);
            break;
        case IZ_LFS_DUPLICATES:
            if ((keys & grid_up) && b->duplicate_cursor) --b->duplicate_cursor;
            else if ((keys & grid_down) && b->duplicate_cursor + 1 < b->duplicate_count) ++b->duplicate_cursor;
            else if (accept && b->duplicate_count) {
                Duplicate *d = &b->duplicates[b->duplicate_cursor];
                d->marked = !d->marked;
                if (d->marked) ++b->duplicate_marked;
                else --b->duplicate_marked;
            } else if ((keys & HidNpadButton_X) && b->duplicate_marked) l->screen = IZ_LFS_CONFIRM_DUPLICATES;
            break;
        case IZ_LFS_CONFIRM_DUPLICATES:
            if (accept) l->screen = IZ_LFS_DELETE_DUPLICATES;
            break;
        case IZ_LFS_DELETE_DUPLICATES:
            if (keys & HidNpadButton_X) delete_duplicates(b);
            break;
        case IZ_LFS_CONFIRM_IMPORT:
            if (accept) {
                appletSetAutoSleepDisabled(true);
                iz_layered_import(l, self);
                appletSetAutoSleepDisabled(false);
                l->screen = IZ_LFS_MESSAGE;
            }
            break;
        case IZ_LFS_DEFAULTS:
            if (keys & HidNpadButton_Y) {
                open_duplicates(b);
                break;
            }
            if (keys & grid_up) l->cursor = 0;
            else if (keys & grid_down) l->cursor = 1;
            else if (keys & HidNpadButton_X) {
                if (l->settings_root[0] && iz_layered_settings_write(l->settings_root, &l->defaults))
                    layered_note(l, "Library defaults saved.");
                else layered_note(l, "Could not save the library defaults.");
                l->cursor = IZ_LAYERED_ROWS - 1;
            } else if (accept) {
                if (!l->cursor) l->defaults.method = (l->defaults.method + 1) % 3;
                else l->defaults.whole = !l->defaults.whole;
            }
            break;
        case IZ_LFS_CHOOSE_DONOR:
            if ((keys & grid_up) && l->cursor > 0) --l->cursor;
            else if ((keys & grid_down) && l->cursor + 1 < l->donor_count + IZ_DONOR_TITLE) ++l->cursor;
            else if (accept) {
                l->settings.mode = l->cursor < IZ_DONOR_TITLE ? l->cursor : IZ_DONOR_TITLE;
                l->settings.donor = l->settings.mode == IZ_DONOR_TITLE ? l->donors[l->cursor - IZ_DONOR_TITLE] : 0;
                l->cursor = 1;
                l->screen = IZ_LFS_SETTINGS;
                l->bits_ok = l->save_ok = l->services_ok = false;
                iz_layered_preview(l);
            }
            break;
        case IZ_LFS_CHOOSE_ARCHIVE:
            if ((keys & grid_up) && l->cursor > 0) --l->cursor;
            else if ((keys & grid_down) && l->cursor + 1 < l->archive_count) ++l->cursor;
            else if (accept) iz_layered_choose_archive(l, self);
            break;
        case IZ_LFS_EXTRACT:
            if (accept) {
                iz_layered_begin_unpack(l);
                if (l->screen == IZ_LFS_EXTRACTING) appletSetAutoSleepDisabled(true);
            }
            break;
        case IZ_LFS_CONFIRM_SAVE:
            if (keys & HidNpadButton_Y) l->screen = IZ_LFS_ENLARGE;
            else if (accept) {
                l->save_ok = true;
                layered_request_start(b, self);
            }
            break;
        case IZ_LFS_CONFIRM_BITS:
            if (accept && !l->warning++) {
                snprintf(l->message, sizeof(l->message),
                         "This 32-bit game can run only over a 32-bit donor with a compatible process layout. Press A again to continue or B to pick another donor.");
            } else if (accept) {
                l->bits_ok = true;
                layered_request_start(b, self);
            }
            break;
        case IZ_LFS_CONFIRM_SERVICES:
            if (accept) {
                l->services_ok = true;
                layered_request_start(b, self);
            }
            break;
        case IZ_LFS_ENLARGE:
            if (accept) {
                lfs_enlarge(l->message, sizeof(l->message));
                iz_layered_preview(l);
                l->screen = IZ_LFS_MESSAGE;
            }
            break;
        case IZ_LFS_REMOVE_SOURCE:
            if (keys & HidNpadButton_X) {
                const Entry *entry = &b->items[b->selected];
                unsigned removed = 0;
                if (iz_delete_game_image(l->path, false, entry->bytes, entry->title_id, &removed)) {
                    snprintf(l->path, sizeof(l->path), "%s", l->folder);
                    l->direct = l->nup = false;
                    b->transfer_refresh = true;
                    l->screen = IZ_LFS_SETTINGS;
                } else layered_note(l, "Could not remove all parts of the original NUP.");
            } else if (accept) l->screen = IZ_LFS_SETTINGS;
            break;
        case IZ_LFS_MESSAGE:
            if (accept) l->screen = IZ_LFS_SETTINGS;
            break;
        default:
            return false;
    }
    return true;
}
