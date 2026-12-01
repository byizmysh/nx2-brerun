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

static void read_layered_donors(IzLayeredSession *l, const char *self) {
    l->donor_count = lfs_titles(l->metadata.kind, l->metadata.aspace, l->id, l->settings.self,
                                l->donors, l->donor_names, IZ_LAYERED_CHOICES);
    if (l->nsz) {
        char path[512];
        if (iz_sibling_path(self, "layered-donors.txt", path, sizeof path)) {
            FILE *log = fopen(path, "w");
            if (log) {
                fprintf(log, "Game %016llx, compatible installed donors: %d\n",
                        (unsigned long long)l->id, l->donor_count);
                for (int i = 0; i < l->donor_count; ++i)
                    fprintf(log, "%016llx %s\n", (unsigned long long)l->donors[i], l->donor_names[i]);
                fclose(log);
            }
        }
    }
}

/* The LayeredFS helpers share state. While a job owns the session, the UI
   shows only the job status and defers all other LayeredFS input. */
static void layered_progress_line(void *context, const char *line) {
    LayeredWork *work = context;
    const size_t length = strcspn(line, "\r\n");
    if (!length) return;
    mutexLock(&work->progress_lock);
    snprintf(work->last_line, sizeof work->last_line, "%.*s", (int)length, line);
    work->progress_changed = true;
    mutexUnlock(&work->progress_lock);
}

static void layered_progress_file(void *context, const char *path) {
    (void)path;
    LayeredWork *work = context;
    mutexLock(&work->progress_lock);
    ++work->operations;
    work->progress_changed = true;
    mutexUnlock(&work->progress_lock);
}

static void run_layered_work(void *argument) {
    Browser *b = argument;
    LayeredWork *work = &b->layered_work;
    IzLayeredSession *l = &b->layered;
    if (work->action == LAYERED_RESTORE || work->action == LAYERED_LAUNCH)
        lfs_hooks(work, layered_progress_line, layered_progress_file);
    switch (work->action) {
        case LAYERED_RESTORE:
            work->result = lfs_put_back(l->message, sizeof l->message);
            break;
        case LAYERED_OPEN:
            iz_layered_open(l, work->self, work->path, display_name(&work->entry),
                            work->entry.title_id, false, false, true);
            l->settings_only = work->settings_only;
            break;
        case LAYERED_DONORS:
            read_layered_donors(l, work->self);
            work->result = l->donor_count;
            break;
        case LAYERED_PREVIEW:
            iz_layered_preview(l);
            work->result = l->preview.donor != 0;
            break;
        case LAYERED_LAUNCH:
            work->result = iz_layered_start(l, work->self);
            break;
        case LAYERED_SAVE_SWITCH_SETTINGS:
            work->result = iz_save_game_settings(work->self, work->entry.title_id, true, &b->settings);
            break;
    }
    lfs_hooks(NULL, NULL, NULL);
    work->ended = armGetSystemTick();
    atomic_store_explicit(&work->finished, true, memory_order_release);
}

static void start_layered_work(Browser *b, const char *self, LayeredAction action) {
    LayeredWork *work = &b->layered_work;
    work->self = self;
    work->action = action;
    work->previous = b->dialog;
    work->seconds = 0;
    mutexInit(&work->progress_lock);
    work->last_line[0] = 0;
    work->visible_line[0] = 0;
    work->operations = 0;
    work->visible_operations = 0;
    work->progress_changed = false;
    work->result = 0;
    work->started = armGetSystemTick();
    atomic_init(&work->finished, false);
    Result rc = threadCreate(&work->thread, run_layered_work, b, NULL, 0x80000, 0x30, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&work->thread);
        if (R_FAILED(rc)) threadClose(&work->thread);
    }
    if (R_FAILED(rc)) {
        char message[160];
        snprintf(message, sizeof message, "Could not start the LayeredFS task (0x%x).", rc);
        if (action == LAYERED_RESTORE) {
            b->layered.support.usable = 0;
            snprintf(b->layered.support.why, sizeof b->layered.support.why, "%s", message);
            iz_layered_log_support(self, &b->layered.support);
            notice(b, message);
        } else if (action == LAYERED_OPEN) {
            notice(b, message);
            b->dialog = DIALOG_NONE;
        } else if (action == LAYERED_SAVE_SWITCH_SETTINGS) {
            b->settings_error = true;
        } else layered_note(&b->layered, message);
        return;
    }
    work->active = true;
    b->dialog = DIALOG_LAYERED_WAIT;
}

static void join_layered_work(LayeredWork *work) {
    threadWaitForExit(&work->thread);
    threadClose(&work->thread);
    work->active = false;
}

static uint64_t layered_available_space(const IzLayeredSession *l) {
    return l->free_bytes + (l->replace_previous ? l->previous_copy.bytes : 0);
}

static void layered_prepare(IzLayeredSession *l) {
    l->free_known = iz_layered_free_space(&l->free_bytes);
    if (l->free_known && l->copy_bytes > layered_available_space(l)) return;
    if (l->screen == IZ_LFS_CONFIRM_COPY && !l->replace_previous) l->keep_previous = true;
    iz_layered_begin_unpack(l);
    if (l->screen == IZ_LFS_EXTRACTING) appletSetAutoSleepDisabled(true);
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
    } else if (l->nsz && !l->folder[0]) {
        if (!l->nsz_cache[0] && !l->import_bytes) {
            iz_layered_measure_import(l);
            if (l->screen == IZ_LFS_EXTRACTING) appletSetAutoSleepDisabled(true);
            return;
        }
        l->copy_bytes = l->import_bytes;
        if (l->nsz_cache[0] && !iz_layered_switch_size(l->nsz_cache, l->unpack_bytes, &l->copy_bytes)) {
            layered_note(l, "The imported ExeFS or a RomFS part is missing or unreadable.");
            return;
        }
        l->free_known = iz_layered_free_space(&l->free_bytes);
        l->replace_previous = false;
        if (!l->keep_previous && iz_layered_previous_switch(l->nsz_target, l->id, &l->previous_copy)) {
            if (!l->previous_copy.name[0]) {
                for (size_t i = 0; i < b->count; ++i) {
                    if (b->items[i].title_id != l->previous_copy.title) continue;
                    snprintf(l->previous_copy.name, sizeof l->previous_copy.name, "%s", display_name(&b->items[i]));
                    break;
                }
            }
            l->replace_previous = true;
            l->screen = IZ_LFS_CONFIRM_COPY;
        } else l->screen = IZ_LFS_EXTRACT;
    } else if (!l->folder[0]) {
        if (l->direct && l->settings.method == IZ_LAYERED_AUTO) queue_direct(b, self, l->path, l->id);
        else layered_note(l, "LayeredFS needs a single romfs.bin or a romfs folder and the original ExeFS.");
    } else if (l->nsz && !l->preview_ready) {
        start_layered_work(b, self, LAYERED_PREVIEW);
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
        l->screen = IZ_LFS_CONFIRM_SAVE;
    } else {
        l->screen = IZ_LFS_START;
    }
}

static void open_layered(Browser *b, const char *self, const char *path, const Entry *entry, bool settings_only) {
    if (entry->switch1) {
        b->layered_work.entry = *entry;
        b->layered_work.settings_only = settings_only;
        snprintf(b->layered_work.path, sizeof b->layered_work.path, "%s", path);
        start_layered_work(b, self, LAYERED_OPEN);
        return;
    }
    IzLayeredSession *l = &b->layered;
    iz_layered_open(l, self, path, display_name(entry), entry->title_id,
                    entry->archive, !entry->layered_only && !entry->needs_exefs, false);
    l->settings_only = settings_only;
    b->dialog = DIALOG_LAYERED;
    if (!settings_only && (!l->settings.ask || l->settings.method == IZ_LAYERED_DIRECT ||
        (!l->support.usable && l->direct && l->settings.method == IZ_LAYERED_AUTO) ||
        (l->direct && !l->folder[0] && l->settings.method == IZ_LAYERED_AUTO))) {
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

static void show_layered_donors(IzLayeredSession *l) {
    if (l->donor_count < 1) {
        layered_note(l, l->donor_count < 0 ? "BreRun could not read the console's installed titles." :
                     l->preview.why[0] ? l->preview.why : "No compatible installed donor was found.");
        return;
    }
    const int offset = l->nsz && !l->settings_only ? 0 : IZ_DONOR_TITLE;
    l->cursor = offset && l->settings.mode < IZ_DONOR_TITLE ? l->settings.mode : 0;
    for (int i = 0; l->settings.mode == IZ_DONOR_TITLE && i < l->donor_count; ++i)
        if (l->donors[i] == l->settings.donor) l->cursor = i + offset;
    l->screen = IZ_LFS_CHOOSE_DONOR;
}

static void layered_pick_donor(Browser *b, const char *self) {
    IzLayeredSession *l = &b->layered;
    if (!l->support.usable)
        layered_note(l, l->nsz && !l->settings_only ?
            "LayeredFS is unavailable in this session. The game's Y menu offers Compatibility mode (experimental)." :
            l->support.why);
    else if (l->settings.method == IZ_LAYERED_DIRECT)
        layered_note(l, "Set Launch method to Automatic or LayeredFS to choose a donor.");
    else if (!l->folder[0] && !l->nsz) {
        if (l->archive) layered_request_start(b, self);
        else layered_note(l, "Choosing a donor requires the original ExeFS and a single romfs.bin or a romfs folder.");
    } else start_layered_work(b, self, LAYERED_DONORS);
}

static void layered_settings_changed(IzLayeredSession *l) {
    l->bits_ok = l->save_ok = l->services_ok = false;
    if (l->nsz) {
        l->preview_ready = false;
        memset(&l->preview, 0, sizeof l->preview);
    } else iz_layered_preview(l);
}

static bool update_layered_work(Browser *b, const char *self) {
    LayeredWork *work = &b->layered_work;
    IzLayeredSession *l = &b->layered;
    if (!atomic_load_explicit(&work->finished, memory_order_acquire)) {
        const unsigned seconds = armTicksToNs(armGetSystemTick() - work->started) / UINT64_C(1000000000);
        mutexLock(&work->progress_lock);
        const bool changed = seconds != work->seconds || work->progress_changed;
        if (work->progress_changed) {
            work->visible_operations = work->operations;
            strcpy(work->visible_line, work->last_line);
        }
        work->progress_changed = false;
        mutexUnlock(&work->progress_lock);
        work->seconds = seconds;
        return changed;
    }
    join_layered_work(work);
    char path[512];
    if (work->action != LAYERED_SAVE_SWITCH_SETTINGS &&
        iz_sibling_path(self, "layered-timing.log", path, sizeof path)) {
        FILE *log = fopen(path, "a");
        if (log) {
            fprintf(log, "%016llx | %s | %llu ms | %d\n", (unsigned long long)l->id,
                    layered_actions[work->action],
                    (unsigned long long)(armTicksToNs(work->ended - work->started) / UINT64_C(1000000)), work->result);
            fclose(log);
        }
    }
    b->dialog = DIALOG_LAYERED;
    switch (work->action) {
        case LAYERED_RESTORE:
            b->transfer_refresh = true;
            b->dialog = work->previous;
            if (work->result < 0) {
                l->support.usable = 0;
                snprintf(l->support.why, sizeof l->support.why, "%.*s", (int)sizeof l->support.why - 1, l->message);
                iz_layered_log_support(self, &l->support);
                notice(b, l->message);
            }
            break;
        case LAYERED_OPEN:
            if (!l->settings_only) {
                if (l->settings.mode == IZ_DONOR_TITLE && l->settings.donor) layered_request_start(b, self);
                else layered_pick_donor(b, self);
            }
            break;
        case LAYERED_DONORS:
            show_layered_donors(l);
            break;
        case LAYERED_PREVIEW:
            layered_request_start(b, self);
            break;
        case LAYERED_LAUNCH:
            switch (work->result) {
                case 0: b->layered_exit = b->exit_requested = true; break;
                case 2: l->screen = IZ_LFS_CONFIRM_SAVE; break;
                case 3: l->warning = 0; l->screen = IZ_LFS_CONFIRM_BITS; break;
                case 4: l->screen = IZ_LFS_CONFIRM_SERVICES; break;
                default: l->screen = IZ_LFS_MESSAGE; break;
            }
            break;
        case LAYERED_SAVE_SWITCH_SETTINGS:
            b->settings_error = !work->result;
            b->dialog = b->settings_error ? DIALOG_CONFIRM_SETTINGS : DIALOG_OPTIONS;
            if (!b->settings_error) b->exit_requested = b->settings_exit;
            break;
    }
    return true;
}

static void layered_settings_input(Browser *b, const char *self, u64 keys) {
    IzLayeredSession *l = &b->layered;
    if (keys & (grid_up | grid_down)) {
        const int step = keys & grid_up ? -1 : 1;
        for (int row = l->cursor + step; row >= 0 && row < IZ_LAYERED_ROWS; row += step) {
            if (l->nsz ? row == 0 || row == 6 : row == IZ_LAYERED_KEEP_ROW) continue;
            l->cursor = row;
            break;
        }
        return;
    }
    if ((keys & HidNpadButton_L) && !l->nsz) {
        iz_layered_settings_read(l->settings_root, &l->defaults);
        l->cursor = 0;
        l->screen = IZ_LFS_DEFAULTS;
        return;
    }
    if (keys & HidNpadButton_X) {
        if (iz_layered_save_game_settings(l))
            layered_note(l, "Launch settings saved.");
        else layered_note(l, l->id ? "Could not save the launch settings to the SD card." :
                                    "Import the game first to save these settings.");
        return;
    }
    const int step = keys & (HidNpadButton_Left | HidNpadButton_StickLLeft) ? -1 :
        keys & (HidNpadButton_Right | HidNpadButton_StickLRight | HidNpadButton_A) ? 1 : 0;
    if (!step) return;
    IzLayeredSettings *s = &l->settings;
    switch (l->cursor) {
        case 0:
            if (l->nsz) return;
            s->method = (s->method + step + 3) % 3;
            break;
        case 1:
            if (keys & HidNpadButton_A) layered_pick_donor(b, self);
            return;
        case 2: s->slot = (s->slot + step + 8) % 9 + 1; break;
        case 3: s->self = !s->self; break;
        case 4: s->self_slot = (s->self_slot + step + 10) % 10; break;
        case 5: s->whole = !s->whole; break;
        case 6:
            if (l->nsz) return;
            s->ask = !s->ask;
            break;
        case 7: s->ngc = !s->ngc; break;
        case IZ_LAYERED_IMPORT_ROW:
            if (keys & HidNpadButton_A) l->screen = IZ_LFS_CONFIRM_IMPORT;
            return;
        case IZ_LAYERED_KEEP_ROW:
            if (l->id) l->keep_prepared = !l->keep_prepared;
            return;
        case IZ_LAYERED_START_ROW:
            if (!(keys & HidNpadButton_A)) return;
            if (l->data[0] && !iz_layered_save_game_settings(l)) {
                layered_note(l, "Could not save the launch settings.");
                return;
            }
            layered_request_start(b, self);
            return;
    }
    if (l->cursor != 6) layered_settings_changed(l);
}

static bool update_layered(Browser *b, const char *self, u64 keys) {
    IzLayeredSession *l = &b->layered;
    const bool launch = l->nsz && !l->settings_only;
    if (l->screen == IZ_LFS_EXTRACTING) {
        const bool was_importing = l->nsz_importing;
        const bool dirty = iz_layered_update_unpack(l, self, keys & HidNpadButton_B);
        if (l->screen != IZ_LFS_EXTRACTING) {
            appletSetAutoSleepDisabled(false);
            b->transfer_refresh = true;
            if ((launch || was_importing) && l->screen == IZ_LFS_SETTINGS) layered_request_start(b, self);
        }
        return dirty;
    }
    if (l->screen == IZ_LFS_START) {
        start_layered_work(b, self, LAYERED_LAUNCH);
        return true;
    }
    if (keys & HidNpadButton_B) {
        if (launch && (l->screen != IZ_LFS_ENLARGE)) {
            b->dialog = DIALOG_NONE;
            return true;
        }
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
        case IZ_LFS_CHOOSE_DONOR: {
            const int offset = launch ? 0 : IZ_DONOR_TITLE;
            if ((keys & grid_up) && l->cursor > 0) --l->cursor;
            else if ((keys & grid_down) && l->cursor + 1 < l->donor_count + offset) ++l->cursor;
            else if (accept) {
                l->settings.mode = l->cursor < offset ? l->cursor : IZ_DONOR_TITLE;
                l->settings.donor = l->settings.mode == IZ_DONOR_TITLE ? l->donors[l->cursor - offset] : 0;
                layered_settings_changed(l);
                if (launch) {
                    if (l->data[0] && !iz_layered_settings_write(l->data, &l->settings))
                        layered_note(l, "Could not save the selected donor.");
                    else layered_request_start(b, self);
                } else {
                    l->cursor = 1;
                    l->screen = IZ_LFS_SETTINGS;
                }
            }
            break;
        }
        case IZ_LFS_CHOOSE_ARCHIVE:
            if ((keys & grid_up) && l->cursor > 0) --l->cursor;
            else if ((keys & grid_down) && l->cursor + 1 < l->archive_count) ++l->cursor;
            else if (accept) iz_layered_choose_archive(l, self);
            break;
        case IZ_LFS_EXTRACT:
            if (accept) layered_prepare(l);
            break;
        case IZ_LFS_CONFIRM_COPY:
            if (keys & grid_up) l->replace_previous = true;
            else if (keys & grid_down) l->replace_previous = false;
            else if (accept) layered_prepare(l);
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
                layered_settings_changed(l);
                l->screen = IZ_LFS_MESSAGE;
            }
            break;
        case IZ_LFS_MESSAGE:
            if (accept && launch) {
                b->dialog = DIALOG_NONE;
            } else if (accept) l->screen = IZ_LFS_SETTINGS;
            break;
        default:
            return false;
    }
    return true;
}
