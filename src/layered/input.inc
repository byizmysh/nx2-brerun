// A launcher may remember a different player. Only the sole local profile
// can be selected unambiguously for a new direct shortcut launch.
static bool shortcut_single_user(uint64_t profile[2]) {
    if (R_FAILED(accountInitialize(AccountServiceType_Application))) return false;
    AccountUid users[8] = {0};
    s32 count = 0;
    const Result rc = accountListAllUsers(users, 8, &count);
    accountExit();
    if (R_FAILED(rc) || count != 1 || !accountUidIsValid(users) || !iz_confirm_launch_profile(users[0].uid))
        return false;
    memcpy(profile, users[0].uid, sizeof users[0].uid);
    return true;
}

static bool queue_direct_with_account(Browser *b, const char *self, const char *path, uint64_t title,
                                      const uint64_t profile[2], int startup_account) {
    b->direct_launch_retry = false;
    if (b->host_platform == IZ_HOST_SWITCH1) {
        const char *leaf = strrchr(path, '/');
        show_switch2_host_required(b, leaf ? leaf + 1 : path);
        return false;
    }
    uint64_t selected[2];
    if (!profile && (startup_account == -2 ? iz_probe_startup_account(path) : startup_account) != 0) {
        const bool ready = b->shortcut_launch ? shortcut_single_user(selected) : iz_cached_launch_profile(selected);
        if (!ready) {
            PselUiSettings picker;
            AccountUid user = {0};
            Result result = pselUiCreate(&picker, PselUiMode_UserSelector);
            if (R_SUCCEEDED(result)) {
                result = pselUiShow(&picker, &user);
                b->profile_picker_returned = true;
            }
            if (R_FAILED(result) || !accountUidIsValid(&user)) {
                notice(b, "Profile selection canceled or unavailable.");
                return false;
            }
            memcpy(selected, user.uid, sizeof selected);
        }
        profile = selected;
    }
    IzLaunchError *error = &b->launch_error;
    *error = (IzLaunchError){.title = title};
    snprintf(error->path, sizeof(error->path), "%s", path);
    if (iz_queue_game(self, path, title, profile, error)) {
        remember_launch_focus(b, path);
        b->exit_requested = true;
        return true;
    }
    iz_log_launch_error(self, error);
    b->direct_launch_retry = error->result != 0;
    b->direct_retry_has_profile = profile != NULL;
    if (profile) memcpy(b->direct_retry_profile, profile, sizeof b->direct_retry_profile);
    b->profile_launch_return = b->dialog;
    b->dialog = DIALOG_LAUNCH_ERROR;
    return false;
}

static bool queue_direct(Browser *b, const char *self, const char *path, uint64_t title,
                         const uint64_t profile[2]) {
    return queue_direct_with_account(b, self, path, title, profile, -2);
}

static void layered_note(IzLayeredSession *l, const char *message) {
    snprintf(l->message, sizeof(l->message), "%s", message);
    iz_layered_show(l, IZ_LFS_MESSAGE);
}

static bool save_mod_edits(IzLayeredSession *l) {
    if (!l->mods_loaded || !iz_modsets_dirty()) return true;
    if (iz_modsets_save()) return true;
    layered_note(l, "Could not save your mod set selection.");
    return false;
}

static void layered_end_clean(IzLayeredSession *l);

static void layered_launch_error(IzLayeredSession *l) {
    const bool donor = l->support.usable && !l->settings_only && !l->preview.content_changed &&
        (l->preview.choose_again || l->preview.donor_memory_error || (l->nsz && iz_layered_has_donor(l)));
    const bool game = !l->settings_only;
    layered_end_clean(l);
    l->fallback_donor = 0;
    l->bits_ok = l->services_ok = false;
    IzLayeredScreen destination = IZ_LFS_MESSAGE;
    if (game) destination = donor ? IZ_LFS_DONOR_ERROR : IZ_LFS_GAME_ERROR;
    if (l->screen == IZ_LFS_MESSAGE) l->screen = destination;
    else iz_layered_show(l, destination);
}

static void layered_failure_note(IzLayeredSession *l, const char *reason) {
    snprintf(l->message, sizeof l->message, "%s", reason);
    layered_launch_error(l);
}

static void layered_pick_donor(Browser *b, const char *self);
static void open_selected_layered_section(Browser *b, const char *self);
static void read_switch_content(Browser *b);

static void choose_another_donor(Browser *b, const char *self, const char *reason) {
    IzLayeredSession *l = &b->layered;
    snprintf(l->donor_issue, sizeof l->donor_issue, "%.*s", (int)sizeof l->donor_issue - 1, reason);
    iz_layered_log_step(l, self, "Donor selection", reason);
    layered_pick_donor(b, self);
}

static Entry layered_game(const Browser *b) {
    Entry game = b->layered_entry;
    if (b->layered.id) game.title_id = b->layered.id;
    snprintf(game.title, sizeof game.title, "%s", b->layered.name);
    return game;
}

static void open_layered_game_options(Browser *b) {
    const Entry game = layered_game(b);
    open_game_options(b, &game, true);
}

static void open_layered_options_editor(Browser *b) {
    IzLayeredSession *l = &b->layered;
    l->edits=(IzLayeredEdits){0};
    b->layered_options.active = true;
    b->layered_options.page = (IzLayeredPage){l->screen, l->cursor};
    b->layered_options.history_count = l->history_count;
    memcpy(b->layered_options.history, l->history, sizeof l->history);
    b->layered_options.settings_only = l->settings_only;
    b->layered_options.saved = l->settings;
    b->layered_options.keep_prepared = l->keep_prepared;
    b->layered_options.preview = l->preview;
    memcpy(b->layered_options.slot, l->slot, sizeof l->slot);
    memcpy(b->layered_options.donor_issue, l->donor_issue, sizeof l->donor_issue);
    b->layered_options.preview_ready = l->preview_ready;
    b->layered_options.save_folder_unavailable = l->save_folder_unavailable;
    b->layered_options.bits_ok = l->bits_ok;
    b->layered_options.services_ok = l->services_ok;
    b->layered_options.saved_changes = false;
    l->settings_only = true;
    l->history_count = 0;
    l->screen = IZ_LFS_SETTINGS;
    l->cursor = iz_layered_row_visible(l, IZ_LAYERED_METHOD_ROW) ? IZ_LAYERED_METHOD_ROW : IZ_LAYERED_DONOR_ROW;
    b->dialog = DIALOG_LAYERED;
}

static void close_layered_options_editor(Browser *b) {
    IzLayeredSession *l = &b->layered;
    l->screen = b->layered_options.page.screen;
    l->cursor = b->layered_options.page.cursor;
    l->history_count = b->layered_options.history_count;
    memcpy(l->history, b->layered_options.history, sizeof l->history);
    l->settings_only = b->layered_options.settings_only;
    l->separate_saves = l->separate_mods = false;
    l->settings = b->layered_options.saved;
    l->keep_prepared = b->layered_options.keep_prepared;
    if (b->layered_options.saved_changes) {
        l->fallback_donor = 0;
        l->preview = (LfsPreview){0};
        l->donor_issue[0] = 0;
        l->preview_ready = l->bits_ok = l->services_ok = false;
    } else {
        l->preview = b->layered_options.preview;
        memcpy(l->slot, b->layered_options.slot, sizeof l->slot);
        memcpy(l->donor_issue, b->layered_options.donor_issue, sizeof l->donor_issue);
        l->preview_ready = b->layered_options.preview_ready;
        l->save_folder_unavailable = b->layered_options.save_folder_unavailable;
        l->bits_ok = b->layered_options.bits_ok;
        l->services_ok = b->layered_options.services_ok;
    }
    b->layered_options.active = false;
    b->layered_options.refresh_donors = l->screen == IZ_LFS_CHOOSE_DONOR;
    if (l->id) b->options_game.title_id = l->id;
    b->dialog = DIALOG_OPTIONS;
}

static bool save_layered_options(Browser *b) {
    IzLayeredSession *l = &b->layered;
    if (!iz_layered_save_game_settings(l)) return false;
    if (b->layered_options.active) {
        b->layered_options.saved = l->settings;
        b->layered_options.keep_prepared = l->keep_prepared;
        b->layered_options.saved_changes = true;
    }
    return true;
}

static void layered_end_clean(IzLayeredSession *l) {
    if (!l->clean_once) return;
    l->settings_only = l->clean_was_settings;
    l->clean_once = false;
}
static void layered_back(Browser *b) {
    IzLayeredSession *l = &b->layered;
#ifdef BR_CARD_UI
    if (l->screen==IZ_LFS_MODSETS && l->mods_loaded && l->id==b->options_game.title_id &&
        b->game_option==GAME_OPTION_MODS) {
        unsigned enabled=0;
        int count=iz_modsets_count();
        for (int i=0;i<count;++i) enabled+=iz_modset_selected(i);
        snprintf(b->content_tags.mods,64,"%u sets selected",enabled);
        b->content_tags.ips[0]=0; // Linked IPS may now be different.
    }
#endif
    const bool back = iz_layered_back(l);
    if (back && l->screen == IZ_LFS_MODSETS && l->mods_loaded && l->cursor >= iz_modsets_count() + 2)
        l->cursor = 0;
    if (!back || l->screen == IZ_LFS_CLEAN_CONFIRM) layered_end_clean(l);
    if (back && !(iz_layered_launch_only(l) && l->screen == IZ_LFS_SETTINGS)) return;
    if (l->home_catalog) {
        iz_home_catalog_close();
        l->home_catalog = false;
    }
    if (b->layered_options.active) close_layered_options_editor(b);
    else b->dialog = b->layered_parent;
}

static void read_layered_donors(IzLayeredSession *l, const char *self) {
    const bool native = l->metadata.kind == 2 || l->metadata.kind == 3;
    const bool catalog = iz_layered_full_donors(l);
    uint64_t excluded = 0;
    if (l->donor_issue[0]) {
        if (l->preview.donor_memory_error || (iz_layered_prefer_running(l) && l->preview.donor))
            excluded = l->preview.donor;
        else if (l->settings.mode == IZ_DONOR_TITLE) excluded = l->settings.donor;
    }
    const bool candidates = iz_layered_donor_candidates(l);
    l->donor_count = lfs_menu_titles(candidates ? LFS_SWITCH1_CANDIDATES : l->metadata.kind, l->metadata.aspace, l->id, l->settings.self,
                                iz_layered_switch1_data(l) && !l->settings_only, l->metadata.kind == 4, excluded,
                                l->donors, l->donor_names, native ? l->donor_users : NULL,
                                catalog ? IZ_LAYERED_CHOICES : 256, catalog ? &l->preview : NULL);
    memset(l->donor_readings, 0, sizeof l->donor_readings);
    if (catalog) {
        const int row = iz_layered_current_row(l);
        if (row >= 0 && !l->donor_users[row].blocked)
            l->donor_readings[row] = lfs_measure_donor(l->metadata.kind, l->id, l->donors[row], 0);
    }
    if (l->nsz || native) {
        char path[512];
        if (iz_app_data_path(self, IZ_LAYERED_DONORS_LOG, path, sizeof path)) {
            FILE *log = fopen(path, "w");
            if (log) {
                fprintf(log, "Game %016llx, %s: %d\n", (unsigned long long)l->id,
                        catalog ? "HOME titles" : native || candidates ? "donor candidates" : "compatible installed donors", l->donor_count);
                for (int i = 0; i < l->donor_count; ++i) {
                    fprintf(log, "%016llx %s", (unsigned long long)l->donors[i], l->donor_names[i]);
                    if (catalog) {
                        const LfsStartupUser row = l->donor_users[i];
                        fprintf(log, " | %s%s | %s%s", lfs_family_name(row.family), row.current ? " (current)" : "",
                            row.blocked ? lfs_donor_reason(row.blocked, l->metadata.kind) : "Eligible",
                            row.low_memory ? " (low native resources)" : row.recommended ? " (recommended)" : "");
                    }
                    if (native) fprintf(log, " | %s", lfs_startup_user_label(l->donor_users[i]));
                    fputc('\n', log);
                }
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
    if (!strncmp(line, "@stage ", 7))
        br_work_stage(&work->phases, line + 7, armTicksToNs(armGetSystemTick()-work->started)/1000000);
    else if (!work->compact_progress)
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

static bool layered_donor_progress(LayeredAction action) {
    return action == LAYERED_RESTORE || action == LAYERED_LAUNCH || action == LAYERED_ENLARGE;
}

static bool refresh_home_packs(IzLayeredSession *l, const char *self) {
    IzTitleDataCandidates folders;
    const uint64_t program = l->home_revision.program;
    return iz_layered_data_candidates(self, program, (program >> 56) == 1, &folders) &&
        iz_home_packs_edit(l->data, &folders, program);
}

static bool prepare_home_packs(IzLayeredSession *l, const char *self, const IzHomeRevision *row) {
    const bool switch1 = (row->program >> 56) == 1;
    struct stat status;
    if (!iz_app_data_prepare(self) ||
        !iz_layered_game_data(self, row->program, switch1, l->data, sizeof l->data)) {
        snprintf(l->message, sizeof l->message, "Could not open this game's data folder.");
        return false;
    }
    if (!iz_layered_recover_home(self, row->program, l->home_application, switch1,
                                 l->message, sizeof l->message)) return false;
    if ((mkdir(l->data, 0777) && errno != EEXIST) || lstat(l->data, &status) || !S_ISDIR(status.st_mode)) {
        snprintf(l->message, sizeof l->message, "Could not open this game's data folder.");
        return false;
    }
    if (!iz_modarchives_auto(l->data, row->program, NULL, NULL, l->message, sizeof l->message)) return false;
    l->id = l->home_application;
    if (refresh_home_packs(l, self)) return true;
    snprintf(l->message, sizeof l->message, "Could not read the resource packs.");
    return false;
}

static bool stop_image_work(void *context) {
    LayeredWork *work = context;
    return atomic_load_explicit(&work->stop_preparing,memory_order_relaxed);
}

static void layered_library_handoff(void *context, LfsHandoffEvent event) {
    Browser *b = context;
    LayeredWork *work = &b->layered_work;
    if (event == LFS_HANDOFF_READY)
        work->focus_revision = iz_library_focus_write(b->cache_dir, &work->launch_focus);
    else
        iz_library_focus_cancel(b->cache_dir, work->focus_revision, &work->launch_focus);
}

static void delete_verified_duplicates(Browser *b) {
    LayeredWork *work = &b->layered_work;
    size_t deleted = 0;
    for (size_t i = 0; i < b->duplicate_count && !stop_image_work(work); ++i) {
        const Duplicate *item = &b->duplicates[i];
        if (!item->marked) continue;
        const Entry *e = &item->game;
        if (item->keep[0]) {
            char copy[512],retained[512];
            if (lfs_in_place() || lfs_language_pending() || iz_return_pending() ||
                !br_base_source(e) || !iz_library_game_path(item->keep) ||
                !join_path(copy,sd_root,e->name) || !join_path(retained,sd_root,item->keep)) continue;
            layered_progress_line(work,display_name(e));
            if (!br_review_match(copy,retained,e->bytes,stop_image_work,layered_progress_line,work) ||
                stop_image_work(work) || lfs_in_place() || lfs_language_pending() || iz_return_pending()) continue;
            unsigned removed=0;
            if (e->nup ? iz_delete_game_image(copy,false,e->bytes,e->title_id,&removed) :
                         iz_delete_switch_archive(copy,e->bytes,false,&removed)) ++deleted;
            continue;
        }
        if (e->nup_addons != NUP_ADDONS_NONE || lfs_in_place() || lfs_language_pending() || iz_return_pending()) continue;
        char path[512];
        struct stat original;
        if (!join_path(path, sd_root, e->name) || lstat(path, &original) || !S_ISREG(original.st_mode) ||
            !iz_layered_verify_nup_duplicate(path, NUP_PREPARED_ROOT, e->title_id, e->nup_index)) continue;
        layered_progress_line(work, display_name(e));
        IzLayeredProgress progress;
        do {
            if (stop_image_work(work)) iz_layered_cancel();
            iz_layered_poll(&progress);
            if (!progress.finished) svcSleepThread(20000000);
        } while (!progress.finished);
        iz_layered_clear();
        if (progress.error[0] || progress.cancelled || stop_image_work(work) ||
            lfs_in_place() || lfs_language_pending() || iz_return_pending()) continue;
        NupPreview preview;
        if (!iz_layered_duplicate(e->title_id, e->nup_index) || !iz_probe_nup(path, &preview) ||
            preview.incomplete || preview.addons != NUP_ADDONS_NONE || preview.title_id != e->title_id ||
            preview.package_version != e->package_version || strcmp(preview.index_digest, e->nup_index)) continue;
        struct stat current;
        if (lstat(path, &current) || !S_ISREG(current.st_mode) || original.st_dev != current.st_dev ||
            original.st_ino != current.st_ino || original.st_size != current.st_size ||
            original.st_mtime != current.st_mtime || original.st_ctime != current.st_ctime ||
            stop_image_work(work)) continue;
        unsigned removed = 0;
        if (iz_delete_game_image(path, false, e->bytes, e->title_id, &removed)) ++deleted;
    }
    snprintf(b->layered.message, sizeof b->layered.message, "Removed %zu verified copies. Kept %zu.",
             deleted, b->duplicate_marked - deleted);
}

#ifdef IZ_HAS_SWITCH1
static bool layered_dlc_progress(void *context, uint64_t done, uint64_t total) {
    char text[96];
    snprintf(text,sizeof text,"Preparing and verifying DLC   %u%%",
             total ? (unsigned)(100.0 * (double)done / (double)total) : 0u);
    layered_progress_line(context,text);
    return true;
}
#endif

static void run_layered_work(void *argument) {
    Browser *b = argument;
    LayeredWork *work = &b->layered_work;
    IzLayeredSession *l = &b->layered;
    if (layered_donor_progress(work->action) || work->action == LAYERED_PREVIEW || work->action == LAYERED_OPEN)
        lfs_hooks(work, layered_progress_line, layered_progress_file);
    switch (work->action) {
        case LAYERED_DIRECT_INSPECT:
#ifdef IZ_DIRECT_ENGINE
            work->engine_error = br_direct_inspect(b);
#endif
            break;
        case LAYERED_DIRECT_BACKUP:
            if (b->direct_backups.mode == IZ_DIRECT_LIST)
                work->result = iz_direct_list(work->self, work->entry.title_id, &b->direct_backups);
            else if (b->direct_backups.mode == IZ_DIRECT_DUPLICATE) {
                work->result = b->recovery_retry || lfs_in_place() ? IZ_SAVE_BACKUP_ERROR :
                    iz_direct_duplicate(work->self, work->entry.title_id, b->direct_cursor, &b->direct_backups.target);
            } else if (b->direct_backups.mode == IZ_DIRECT_RESTORE) {
                const IzDirectBackups *list = &b->direct_backups;
                work->result = list->selected < list->count ? iz_direct_restore(work->self, work->entry.title_id,
                    list->items + list->selected, list->target) : IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
            } else work->result = iz_backup_saves(work->self, work->entry.title_id, b->backup_label);
            break;
        case LAYERED_RETURN_SNAPSHOT:
            work->result = iz_commit_return_snapshot(&b->return_snapshot, b->return_snapshot_message,
                                                      sizeof b->return_snapshot_message);
            break;
        case LAYERED_IMPORT_SAVE:
            iz_layered_import(l, work->self);
            break;
        case LAYERED_HISTORY_SAVE:
            if (history_job_in_background(b->history_job)) history_run_job(b, work->self);
            break;
        case LAYERED_HISTORY_TARGETS:
            history_restore_targets(b, work->self);
            break;
        case LAYERED_BUILD_IMAGE:
            work->result = iz_prepare_romfs(l->folder,l->romfs_source,l->data,stop_image_work,
                                             layered_progress_line,work,l->message,sizeof l->message);
            break;
        case LAYERED_PATCH_CHANGE:
            l->message[0] = 0;
            work->result = iz_patch_catalog_toggle(l->data, b->layered_entry.nup ? l->path : l->folder, l->cursor,l->message,sizeof l->message);
            break;
        case LAYERED_PATCH_SOURCE:
            iz_patch_source_open(l->cursor, l->data);
            break;
        case LAYERED_PATCH_CATALOG:
            l->message[0] = 0;
            iz_patch_catalog_scan(l->data, b->layered_entry.nup ? l->path : l->folder);
            break;
        case LAYERED_IPS:
            ips_work(b,work->self);
            break;
        case LAYERED_UPDATE_READ:
            refresh_content(b,work->self);
            break;
        case LAYERED_UPDATE_CHANGE:
            work->result=change_content(b,work->self);
            break;
        case LAYERED_ATMOSPHERE_READ:
            work->result = iz_atmosphere_inspect(l->data, &l->atmosphere);
            break;
        case LAYERED_ATMOSPHERE_CHANGE: {
            const bool saved = iz_atmosphere_set_enabled(l->data, !l->atmosphere.enabled);
            work->result = iz_atmosphere_inspect(l->data, &l->atmosphere) && saved;
            if (!saved) snprintf(l->atmosphere.message, sizeof l->atmosphere.message,
                                 "Could not save the Atmosphere preference. Check card access.");
            break;
        }
        case LAYERED_MOD_SETS:
            work->result = iz_modarchives_auto(l->data, l->id, layered_progress_line, work, l->message, sizeof l->message) &&
                           iz_modsets_edit(l->data);
            l->mods_loaded = work->result != 0;
            if (work->result) iz_atmosphere_inspect(l->data, &l->atmosphere);
            break;
        case LAYERED_MOD_REFRESH:
            l->message[0] = 0;
            if (l->screen == IZ_LFS_MODZIP && !iz_modarchives_list(l->data, l->message, sizeof l->message)) {
                work->result = 0;
                break;
            }
            if (l->home_catalog) work->result = refresh_home_packs(l, work->self);
            else {
                work->result = iz_modsets_edit(l->data);
                l->mods_loaded = work->result != 0;
            }
            break;
        case LAYERED_MOD_PREPARE:
            work->result = iz_modsets_edit(l->data);
            break;
        case LAYERED_MOD_PROFILES:
            work->result = (l->screen != IZ_LFS_MODS_MENU || iz_modsets_edit(l->data)) && iz_modprofiles_list();
            break;
        case LAYERED_MOD_INBOX:
            l->message[0] = 0;
            work->result = iz_modarchives_auto(l->data, l->home_catalog ? l->home_revision.program : l->id,
                                             layered_progress_line, work, l->message, sizeof l->message);
            iz_atmosphere_inspect(l->data, &l->atmosphere);
            break;
        case LAYERED_HOME_PACKS:
            work->result = prepare_home_packs(l, work->self, &l->home_revision);
            break;
        case LAYERED_HOME_TITLES:
            work->result = iz_home_titles_refresh();
            break;
        case LAYERED_HOME_VERSIONS:
            work->result = iz_home_versions_refresh(l->home_application);
            l->home_observed = iz_home_confirmed_program();
            break;
        case LAYERED_HOME_REVIEW: {
            l->message[0] = 0;
            const IzHomePackRow row = l->home_catalog ? iz_home_pack_at(l->cursor) :
                (IzHomePackRow){.data = l->data, .name = iz_modset_name(l->screen == IZ_LFS_MODS_MENU ? l->mod_focus : l->cursor)};
            const IzHomeRevision *revision = l->home_catalog ? &l->home_revision : NULL;
            work->result = iz_home_resource_review(&row, l->id, revision, &l->home_pack, l->message, sizeof l->message);
            break;
        }
        case LAYERED_HOME_CHANGE: {
            l->message[0] = 0;
            const char *data = l->home_catalog ? l->home_pack.data : l->data;
            work->result = iz_home_resource_change(data, l->id, &l->home_pack, l->message, sizeof l->message);
            if (work->result && l->home_catalog && !refresh_home_packs(l, work->self))
                snprintf(l->message, sizeof l->message, "HOME resources changed. Reopen the pack list to refresh it.");
            break;
        }
        case LAYERED_MOD_INSPECT:
            l->message[0] = 0;
            work->result = iz_modarchive_inspect(l->data, l->mod_zip, l->home_catalog ? l->home_revision.program : l->id, &l->mod_archive, l->message, sizeof l->message);
            break;
        case LAYERED_MOD_INSTALL:
            l->message[0] = 0;
            work->result = iz_modarchive_install(l->data, l->mod_zip, l->home_catalog ? l->home_revision.program : l->id, &l->mod_archive, layered_progress_file, work, l->message, sizeof l->message);
            if (work->result && !(l->home_catalog ? refresh_home_packs(l, work->self) : iz_modsets_edit(l->data)))
                snprintf(l->message, sizeof l->message, "Pack installed. Reopen the mod list to refresh it.");
            break;
        case LAYERED_MOD_DELETE_REVIEW: {
            IzModRemoval reviewed;
            l->message[0] = 0;
            work->result = !lfs_in_place() && iz_mod_remove_review(l->data, l->mod_removal.name,
                l->mod_removal.archive, &reviewed, l->message, sizeof l->message);
            if (work->result) l->mod_removal = reviewed;
            else if (!l->message[0]) snprintf(l->message, sizeof l->message, "Finish recovery of the previous game first.");
            break;
        }
        case LAYERED_MOD_DELETE:
            l->message[0] = 0;
            work->result = !lfs_in_place();
            if (work->result && !l->mod_removal.archive)
                work->result = iz_modset_disable_for_removal(l->data, l->mod_removal.name);
            if (work->result) work->result = iz_mod_remove(l->data, &l->mod_removal, l->message, sizeof l->message);
            if (work->result) {
                work->result = l->mod_removal.archive ? iz_modarchives_list(l->data, l->message, sizeof l->message) : iz_modsets_edit(l->data);
                if (!l->mod_removal.archive) l->mods_loaded = work->result;
            }
            if (!work->result && !l->message[0]) snprintf(l->message, sizeof l->message, "Could not finish the mod deletion. Reopen the mod library.");
            break;
        case LAYERED_RESTORE:
            work->result = lfs_put_back(l->message, sizeof l->message);
            break;
        case LAYERED_OPEN:
            if (game_is_switch2(&work->entry)) l->support = iz_path_observe(&l->paths_grant);
            if (work->entry.collection)
                iz_layered_open_member(l, work->self, work->path, display_name(&work->entry), work->entry.title_id);
            else iz_layered_open(l, work->self, work->path, display_name(&work->entry),
                            work->entry.title_id, false, false, work->entry.switch1);
            l->settings_only = work->settings_only;
            l->prepared_switch2 = !work->entry.switch1 && game_is_switch2(&work->entry);
            if (l->prepared_switch2 && !l->settings_unreadable && !work->settings_only && work->entry.loose &&
                ((work->entry.title_id & ~UINT64_C(0xfff)) != l->id ||
                 (l->sibling_parts && work->entry.bytes != l->metadata.bytes))) {
                l->folder[0] = 0;
                l->settings_unreadable = true;
                l->screen = IZ_LFS_MESSAGE;
                snprintf(l->message, sizeof l->message, "The selected game changed. Refresh the library and try again.");
            }
            l->prepared_switch1 = !work->entry.switch1 && !l->prepared_switch2;
            if (l->prepared_switch1) l->settings.method = IZ_LAYERED_ENABLED;
            if (l->prepared_switch2 && !l->metadata.kind) l->metadata.kind = work->entry.switch2_edition ? 3 : 2;
            if (l->nsz && !l->settings_only && l->support.usable && b->host_platform == IZ_HOST_SWITCH1)
                l->host_candidate = b->host_program_id;
            break;
        case LAYERED_RETURN_CHOICES:
            work->result = iz_return_choices(l->return_donor);
            break;
        case LAYERED_RETURN_FILES:
            work->result = lfs_return_files(l->return_donor, l->return_home, l->return_new, l->message, sizeof l->message);
            break;
        case LAYERED_DONORS:
            if (l->checking_donor) {
                const int row = br_donor_focus(l);
                if (row >= 0) {
                    BrDonorReading r = lfs_measure_donor(l->metadata.kind, l->id, l->donors[row], 1);
                    l->donor_readings[row] = r;
                    if (r.measured && (l->preview.requested_srs || l->preview.requested_stack))
                        l->donor_users[row].low_memory = iz_donor_memory_fit(l->preview.requested_srs,
                            l->preview.requested_stack, r.reserve, r.stack) == IZ_DONOR_MEMORY_SMALL;
                    if (!r.measured || l->donor_users[row].low_memory) l->donor_users[row].recommended = 0;
                }
                break;
            }
            read_layered_donors(l, work->self);
            work->result = l->donor_count;
            break;
        case LAYERED_PREVIEW:
            iz_layered_preview(l);
            work->result = l->preview.donor != 0;
            break;
        case LAYERED_SPACE:
            iz_layered_measure_space(l, work->self);
            break;
        case LAYERED_ENLARGE:
            if (!iz_layered_check_save_folder(l)) {
                work->result = -1;
                break;
            }
            iz_layered_log_step(l, work->self, "Resize donor save", "Started");
            work->result = lfs_enlarge(&l->preview, l->data, l->message, sizeof l->message);
            iz_layered_log_step(l, work->self, "Resize donor save", l->message);
            break;
        case LAYERED_EXTERNAL_CHECK:
            work->result = iz_external_recheck_for_launch(l->external_endpoint[0] ? IZ_EXTERNAL_PC : IZ_EXTERNAL_USB,
                                                         l->external_endpoint, &l->external, l->folder,
                                                         stop_image_work, work);
            break;
        case LAYERED_LAUNCH:
            if (l->sibling_parts) {
                work->result = -1;
                if (lfs_in_place() || lfs_language_pending()) {
                    snprintf(l->message, sizeof l->message, "Reopen BreRun to finish recovery first.");
                    break;
                }
                if (!iz_split_stage(l->folder, l->id, l->metadata.bytes, l->metadata.romfs_parts,
                                    l->message, sizeof l->message)) break;
                l->sibling_parts = false;
                iz_layered_log_step(l, work->self, "Split RomFS", "Moved numbered parts into romfs.bin for both launch methods.");
            }
            l->select_user = layered_select_user;
#ifdef IZ_HAS_SWITCH1
            l->dlc_progress = layered_dlc_progress;
            l->dlc_context = work;
#endif
            work->result = iz_layered_start(l, work->self, layered_library_handoff, b);
            l->select_user = NULL;
#ifdef IZ_HAS_SWITCH1
            l->dlc_progress = NULL;
            l->dlc_context = NULL;
#endif
            iz_layered_log_step(l, work->self, "Launch", work->result == 0 ? "Horizon accepted the request" : l->message);
            break;
        case LAYERED_SAVE_SWITCH_SETTINGS:
            work->result = iz_save_game_settings(work->self, b->game_settings_title, true, &b->settings);
            break;
        case LAYERED_DELETE_DUPLICATES:
            delete_verified_duplicates(b);
            break;
    }
    lfs_hooks(NULL, NULL, NULL);
    work->ended = armGetSystemTick();
    char path[512];
    if (work->action != LAYERED_SAVE_SWITCH_SETTINGS && work->action != LAYERED_PATCH_SOURCE &&
        work->action != LAYERED_DIRECT_INSPECT && work->action != LAYERED_DIRECT_BACKUP && work->action != LAYERED_RETURN_SNAPSHOT && work->action != LAYERED_IMPORT_SAVE &&
        work->action != LAYERED_HISTORY_SAVE && work->action != LAYERED_HISTORY_TARGETS &&
        work->action != LAYERED_IPS && work->action != LAYERED_UPDATE_READ && work->action != LAYERED_UPDATE_CHANGE &&
        !layered_work_opens_mod_list(work->action) &&
        iz_app_data_path(work->self, IZ_LAYERED_TIMING_LOG, path, sizeof path)) {
        FILE *log = fopen(path, "a");
        if (log) {
            fprintf(log, "%016llx | %016llx | %s | %llu ms | %d\n", (unsigned long long)l->attempt,
                    (unsigned long long)l->id,
                    layered_actions[work->action],
                    (unsigned long long)(armTicksToNs(work->ended - work->started) / UINT64_C(1000000)), work->result);
            const uint64_t elapsed = armTicksToNs(work->ended - work->started)/1000000;
            if (elapsed >= 500) for (unsigned i=0;i<work->phases.count;i++) {
                uint64_t end=i+1<work->phases.count ? work->phases.stage[i+1].start : elapsed;
                fprintf(log,"  %s | %llu ms\n",work->phases.stage[i].title,
                    (unsigned long long)(end-work->phases.stage[i].start));
            }
            fclose(log);
        }
    }
    atomic_store_explicit(&work->finished, true, memory_order_release);
}

static void start_layered_work(Browser *b, const char *self, LayeredAction action) {
    LayeredWork *work = &b->layered_work;
    if (work->active) return;
    if (action == LAYERED_LAUNCH) {
        work->launch_focus = capture_launch_focus(b, b->layered.path);
        work->focus_revision = 0;
    }
    work->self = self;
    work->action = action;
    work->compact_progress = (action == LAYERED_DIRECT_INSPECT && !work->nsp.writing) || action == LAYERED_DIRECT_BACKUP || action == LAYERED_IPS || action == LAYERED_UPDATE_READ || action == LAYERED_UPDATE_CHANGE || action == LAYERED_IMPORT_SAVE || action == LAYERED_HISTORY_SAVE ||
        action == LAYERED_HISTORY_TARGETS || layered_work_opens_mod_list(action) ||
        (layered_donor_progress(action) && !b->original_global_settings.progress_screens);
    work->previous = b->dialog;
    work->back_requested = false;
    work->seconds = work->half_seconds = 0;
    work->phases.count = 0;
    work->visible_stage[0] = 0;
    mutexInit(&work->progress_lock);
    work->last_line[0] = 0;
    work->nsp_clock=(BrNspClock){0};
    work->nsp_rate=work->visible_nsp_rate=(BrNspSample){0};
    work->visible_line[0] = 0;
    work->operations = 0;
    work->visible_operations = 0;
    work->progress_changed = false;
    work->result = 0;
    work->started = armGetSystemTick();
    atomic_init(&work->finished, false);
    atomic_init(&work->stop_preparing, false);
    atomic_init(&work->user_state, LFS_USER_IDLE);
    work->restore_sleep = false;
    work->pc_owner = false;
    work->check_before_resize = false;
#ifdef IZ_DIRECT_ENGINE
    if (action == LAYERED_DIRECT_INSPECT && work->engine_pc[0]) {
        if (!iz_network_acquire()) {
            direct_note(b, "Network unavailable. Reconnect and try again.");
            return;
        }
        work->pc_owner = true;
    }
#endif
    if (action == LAYERED_EXTERNAL_CHECK && b->layered.external_endpoint[0]) {
        if (!iz_network_acquire()) {
            b->dialog = DIALOG_LAYERED;
            layered_note(&b->layered, "Network unavailable. Reconnect to the PC and try again.");
            return;
        }
        work->pc_owner = true;
    }
    Result rc = threadCreate(&work->thread, run_layered_work, b, NULL, 0x80000, 0x30, -2);
    if (R_SUCCEEDED(rc)) {
        const bool keep_awake = action == LAYERED_MOD_INSTALL || action == LAYERED_MOD_SETS ||
                                (action == LAYERED_DIRECT_INSPECT && work->nsp.writing) ||
                                action == LAYERED_MOD_INBOX || action == LAYERED_HOME_PACKS ||
                                action == LAYERED_MOD_DELETE || action == LAYERED_HOME_CHANGE ||
                                action == LAYERED_IMPORT_SAVE || action == LAYERED_HISTORY_SAVE ||
                                action == LAYERED_RETURN_SNAPSHOT || action == LAYERED_DIRECT_BACKUP ||
                                action == LAYERED_RETURN_FILES || action == LAYERED_DELETE_DUPLICATES ||
                                (action == LAYERED_RESTORE && iz_return_pending());
        bool sleep_disabled;
        work->restore_sleep = keep_awake && R_SUCCEEDED(appletIsAutoSleepDisabled(&sleep_disabled)) &&
                              !sleep_disabled && R_SUCCEEDED(appletSetAutoSleepDisabled(true));
        // Publish the waiting page before the worker can inspect its UI context.
        work->active = true;
        b->dialog = DIALOG_LAYERED_WAIT;
        rc = threadStart(&work->thread);
        if (R_FAILED(rc)) {
            if (work->restore_sleep) appletSetAutoSleepDisabled(false);
            work->restore_sleep = false;
            threadClose(&work->thread);
        }
    }
    if (R_FAILED(rc)) {
        if (work->pc_owner) iz_network_release();
        work->pc_owner = false;
        work->active = false;
        b->dialog = work->previous;
        char message[160];
        snprintf(message, sizeof message, "Could not start the LayeredFS task (0x%x).", rc);
#ifdef IZ_DIRECT_ENGINE
        if (action == LAYERED_DIRECT_INSPECT) {
            snprintf(message, sizeof message, "Could not start the Direct task (0x%x).", rc);
            direct_note(b,message);
            return;
        }
#endif
        if (action == LAYERED_RESTORE) {
            recovery_interrupted(b, self, message);
        } else if (action == LAYERED_DIRECT_BACKUP) {
            b->backup_result = IZ_SAVE_BACKUP_ERROR;
        } else if (action == LAYERED_RETURN_SNAPSHOT) {
            snprintf(b->return_snapshot_message, sizeof b->return_snapshot_message, "%s",
                     "Could not start the copy. Press A to retry.");
        } else if (action == LAYERED_HISTORY_SAVE || action == LAYERED_HISTORY_TARGETS) {
            b->history_job = HISTORY_NO_ACTION;
            strcpy(b->history_message, ui_label("Could not start the save task. Press A to retry."));
        } else if (action == LAYERED_OPEN) {
            notice(b, message);
            b->dialog = b->layered_parent;
        } else if (action == LAYERED_SAVE_SWITCH_SETTINGS) {
            b->settings_error = true;
        } else layered_note(&b->layered, message);
        return;
    }
}

static void confirm_donor_resize(Browser *b, const char *self) {
    if (b->layered_work.active) return;
    if (b->layered.external.title) {
        start_layered_work(b, self, LAYERED_EXTERNAL_CHECK);
        // Only the UI thread reads this continuation after joining the worker.
        b->layered_work.check_before_resize = b->layered_work.active;
    } else {
        start_layered_work(b, self, LAYERED_ENLARGE);
    }
}

static void join_layered_work(LayeredWork *work) {
    threadWaitForExit(&work->thread);
    if (work->pc_owner) iz_network_release();
    work->pc_owner = false;
    if (work->restore_sleep) appletSetAutoSleepDisabled(false);
    work->restore_sleep = false;
    threadClose(&work->thread);
    work->active = false;
}

static void layered_prepare(IzLayeredSession *l, const char *self) {
    l->free_known = iz_layered_free_space(&l->free_bytes);
    if (iz_space_warning(&l->space, l->copy_bytes, l->free_bytes, l->free_known) == IZ_SPACE_SHORT) return;
    if (l->screen == IZ_LFS_CONFIRM_COPY) {
        l->replace_confirmed = l->replace_previous;
        if (!l->replace_previous) l->keep_previous = true;
    }
    iz_layered_begin_unpack(l, self);
    if (l->screen == IZ_LFS_MESSAGE) layered_launch_error(l);
    if (l->screen == IZ_LFS_EXTRACTING) appletSetAutoSleepDisabled(true);
}

static void layered_request_start(Browser *b, const char *self);

static void review_preparation_space(Browser *b, const char *self, IzLayeredScreen destination) {
    b->layered.space_screen = destination;
    start_layered_work(b, self, LAYERED_SPACE);
}

static void layered_choose_archive(Browser *b, const char *self, int index) {
    IzLayeredSession *l = &b->layered;
    const IzLayeredArchiveEntry *entry = &l->choices[index];
    if (b->host_platform == IZ_HOST_SWITCH1 && iz_program_platform(entry->title) == IZ_HOST_SWITCH2) {
        show_switch2_host_required(b, entry->name[0] ? entry->name : l->name);
        return;
    }
    iz_layered_choose_archive(l, self, index);
    if (l->settings_unreadable) return;
    if (l->folder[0]) layered_request_start(b, self);
    else review_preparation_space(b, self, IZ_LFS_EXTRACT);
}

static void layered_request_start(Browser *b, const char *self) {
    IzLayeredSession *l = &b->layered;
    if (l->settings_unreadable) return;
    if (host_blocks_game(b, &b->layered_entry) ||
        (b->host_platform == IZ_HOST_SWITCH1 && iz_program_platform(l->id) == IZ_HOST_SWITCH2)) {
        show_switch2_host_required(b, l->name);
        return;
    }
    if (!l->external.title && (iz_layered_method(l) == IZ_LAYERED_DIRECT ||
        (!l->support.usable && iz_layered_method(l) == IZ_LAYERED_AUTO))) {
        if (l->direct) queue_direct(b, self, l->path, l->id, NULL);
        else layered_failure_note(l, l->support.usable ? "This game needs LayeredFS." : l->support.why);
        return;
    }
    if (!l->support.usable) {
        layered_failure_note(l, l->support.why);
    } else if (l->nsz && !l->settings_only && !iz_layered_has_donor(l)) {
        layered_pick_donor(b, self);
    } else if (l->archive && !l->archive_title && !l->folder[0]) {
        l->archive_count = iz_layered_archive_games(l->path, l->keys, l->choices, IZ_LAYERED_ARCHIVE_TITLES,
                                                   l->message, sizeof(l->message));
        if (l->archive_count < 1) layered_launch_error(l);
        else if (l->archive_count == 1) layered_choose_archive(b, self, 0);
        else {
            iz_layered_show(l, IZ_LFS_CHOOSE_ARCHIVE);
            l->cursor = 0;
        }
    } else if (l->nsz && !l->folder[0]) {
        if (!l->nsz_cache[0] && !l->import_bytes) {
            iz_layered_measure_import(l, self);
            if (l->screen == IZ_LFS_MESSAGE) layered_launch_error(l);
            if (l->screen == IZ_LFS_EXTRACTING) appletSetAutoSleepDisabled(true);
            return;
        }
        l->copy_bytes = l->import_bytes;
        if (l->nsz_cache[0] && !iz_layered_switch_size(l->nsz_cache, l->unpack_bytes, &l->copy_bytes)) {
            layered_failure_note(l, "Check ExeFS and RomFS on microSD. Parts may be missing, unreadable or mixed with another copy.");
            return;
        }
        l->replace_previous = l->replace_confirmed;
        if (!l->replace_confirmed && !l->keep_previous && iz_layered_previous_switch(l->nsz_target, l->id, &l->previous_copy)) {
            if (!l->previous_copy.name[0]) {
                for (size_t i = 0; i < b->count; ++i) {
                    if (b->items[i].title_id != l->previous_copy.title) continue;
                    br_display_copy(l->previous_copy.name,sizeof l->previous_copy.name,display_name(&b->items[i]));
                    break;
                }
            }
            l->replace_previous = false;
            review_preparation_space(b, self, IZ_LFS_CONFIRM_COPY);
        } else review_preparation_space(b, self, IZ_LFS_EXTRACT);
    } else if (!l->folder[0]) {
        if (l->direct && iz_layered_method(l) == IZ_LAYERED_AUTO) queue_direct(b, self, l->path, l->id, NULL);
        else layered_failure_note(l, l->prepared_switch2 ?
            "Check the original ExeFS and RomFS. Numbered files must start at romfs.bin.00 with no gaps." :
            "LayeredFS needs a romfs.bin image, a romfs.bin part folder or a romfs folder and the original ExeFS.");
    } else if (!l->preview_ready) {
        start_layered_work(b, self, LAYERED_PREVIEW);
    } else if (l->save_folder_unavailable) {
        layered_note(l, l->preview.why);
    } else if (!l->preview.donor && (l->preview.choose_again || iz_layered_launch_only(l))) {
        l->host_candidate = 0;
        choose_another_donor(b, self, l->preview.why);
    } else if (!l->preview.donor) {
        iz_layered_log_step(l, self, "Launch preview", l->preview.why);
        layered_failure_note(l, l->preview.why[0] ? l->preview.why : "No compatible installed donor was found.");
    } else if (lfs_needs_save_choice(iz_layered_card_saves(l), &l->preview, l->fallback_donor)) {
        iz_layered_show(l, IZ_LFS_CONFIRM_ROUTE);
    } else if (l->preview.bits_unknown && !l->bits_ok) {
        snprintf(l->message, sizeof(l->message),
                 "%s could not be verified as 32-bit. Continue only if it is a 32-bit title with a compatible process layout.",
                 l->preview.name);
        iz_layered_show(l, IZ_LFS_CONFIRM_BITS);
    } else if (l->preview.services[0] && !l->services_ok) {
        snprintf(l->message, sizeof(l->message), "The game may fail on %.160s when it uses: %.350s. Continue with this donor?",
                 l->preview.name, l->preview.services);
        iz_layered_show(l, IZ_LFS_CONFIRM_SERVICES);
    } else if (l->preview.small) {
        iz_layered_show(l, IZ_LFS_CONFIRM_SAVE);
    } else {
        start_layered_work(b, self, l->external.title ? LAYERED_EXTERNAL_CHECK : LAYERED_LAUNCH);
    }
}

static void open_layered(Browser *b, const char *self, const char *path, const Entry *entry, bool settings_only) {
    b->layered_parent = b->dialog;
    b->layered_entry = *entry;
    b->layered_options.refresh_donors = false;
    const bool prepared_switch1 = entry->loose && entry->layered_only &&
        (entry->title_id >> 56) == 1 && !entry->switch2_edition;
    const bool prepared_switch2 = entry->loose && entry->layered_only && game_is_switch2(entry);
    if (entry->switch1 || prepared_switch1 || prepared_switch2) {
        b->layered_work.entry = *entry;
        b->layered_work.settings_only = settings_only;
        b->layered_work.settings_section = b->game_option;
        snprintf(b->layered_work.path, sizeof b->layered_work.path, "%s", path);
        start_layered_work(b, self, LAYERED_OPEN);
        return;
    }
    IzLayeredSession *l = &b->layered;
    iz_layered_open(l, self, entry->nup ? "" : path, display_name(entry), entry->title_id,
                    !entry->nup && entry->archive, !entry->layered_only && !entry->needs_exefs, false);
    l->settings_only = settings_only;
    if (entry->nup) snprintf(l->path, sizeof l->path, "%s", path);
    if (l->settings_unreadable) {
        b->dialog = DIALOG_LAYERED;
        return;
    }
    if (!settings_only && entry->loose && game_is_switch2(entry) && l->direct &&
        l->settings.method != IZ_LAYERED_ENABLED) {
        queue_direct(b, self, l->path, l->id, NULL);
        return;
    }
    if (!settings_only || b->game_option != GAME_OPTION_MODS) iz_layered_preview(l);
    b->dialog = DIALOG_LAYERED;
    if (settings_only) open_selected_layered_section(b, self);
    if (!settings_only && (!l->settings.ask || l->settings.method == IZ_LAYERED_DIRECT ||
        (entry->loose && iz_layered_switch2_session(l) && l->settings.method == IZ_LAYERED_ENABLED) ||
        (!l->support.usable && l->direct && l->settings.method == IZ_LAYERED_AUTO) ||
        (l->direct && !l->folder[0] && l->settings.method == IZ_LAYERED_AUTO))) {
        layered_request_start(b, self);
    }
}

static void open_nup_layered_saves(Browser *b, const char *self) {
    Entry game = b->options_game;
    game.nup = false;
    game.loose = game.layered_only = true;
    if (switch1_nup(&b->options_game)) game.switch2_edition=false;
    else game.switch2_edition = (game.title_id >> 56) != 4;
    open_layered(b, self, "", &game, true);
}

static void open_layered_section(Browser *b, const char *self) {
    if (b->options_from_layered) {
        open_layered_options_editor(b);
        open_selected_layered_section(b,self);
    } else {
        char path[512];
        if (join_path(path,view_path(b),b->options_game.name)) open_layered(b,self,path,&b->options_game,true);
        else notice(b,"The game path is too long.");
    }
}

static void open_game_saves(Browser *b, const char *self) {
    const Entry *game = &b->options_game;
    if (!b->options_from_layered && switch1_nup(game)) {
        open_nup_layered_saves(b,self);
    } else if (b->options_from_layered || game->switch1 || game->layered_only) {
        open_layered_section(b,self);
    } else if (game->nup) {
        bool layered;
        if (!iz_read_game_layered_launch(self, game->title_id, &layered))
            notice(b, "Could not read the saved launch method. Check microSD and try again.");
        else if (layered) open_nup_layered_saves(b, self);
        else open_saves(b);
    } else open_saves(b);
}

static void open_duplicates(Browser *b) {
    free(b->duplicates);
    b->duplicates = NULL;
    b->duplicate_count = b->duplicate_cursor = b->duplicate_marked = 0;
    const size_t hidden = b->archive_excluded ? b->archive_excluded_count : 0;
    if (b->view != VIEW_LIBRARY || b->scanning || b->recovery_retry || hidden > SIZE_MAX - b->count) {
        layered_note(&b->layered, "Wait for the library scan and donor recovery to finish.");
        return;
    }
    const size_t cap = b->count + hidden;
    b->duplicates = cap ? calloc(cap, sizeof(*b->duplicates)) : NULL;
    if (cap && !b->duplicates) {
        layered_note(&b->layered, "Could not allocate the duplicate list.");
        return;
    }
    b->duplicate_count = br_review_list(b->duplicates, cap, b->items, b->count, b->archive_excluded, hidden);
    iz_layered_show(&b->layered, IZ_LFS_DUPLICATES);
}

static void show_layered_donors(IzLayeredSession *l) {
    if (l->donor_count < 1) {
        if (l->screen == IZ_LFS_CHOOSE_DONOR) iz_layered_back(l);
        layered_note(l, l->donor_count < 0 ? "BreRun could not read the console's installed titles." :
                     l->donor_issue[0] ? l->donor_issue : l->preview.why[0] ? l->preview.why :
                     l->metadata.kind == 4 ? "This game needs a verified 32-bit Switch donor with the same address-space layout." :
                     l->metadata.kind == 3 ? "Choose an installed Switch 2 Edition or a 64-bit Switch 1 game as the donor." :
                     l->metadata.kind == 1 ? "Choose an installed 64-bit Switch 1 game as the donor." :
                     "No compatible installed donor was found.");
        return;
    }
    iz_layered_show(l, IZ_LFS_CHOOSE_DONOR);
    const int offset = iz_layered_donor_modes(l);
    l->cursor = l->settings.mode < (unsigned)offset ? (int)l->settings.mode : 0;
    if (l->donor_issue[0] && l->preview.donor_memory_error) {
        l->cursor = offset;
        return;
    }
    if (iz_layered_prefer_running(l)) { l->cursor = IZ_DONOR_AUTO; return; }
    for (int i = 0; l->settings.mode == IZ_DONOR_TITLE && i < l->donor_count; ++i)
        if (l->donors[i] == l->settings.donor) l->cursor = i + offset;
}

static void layered_pick_donor(Browser *b, const char *self) {
    IzLayeredSession *l = &b->layered;
    if (l->support.usable && !l->settings_only && l->nsz && !l->nsz_cache[0] && !l->import_bytes) {
        iz_layered_measure_import(l, self);
        l->pick_after_measure = l->screen == IZ_LFS_EXTRACTING;
        if (l->pick_after_measure) appletSetAutoSleepDisabled(true);
        return;
    }
    if (!l->support.usable)
        layered_note(l, l->nsz && !l->settings_only ?
            "LayeredFS is unavailable in this session. The game's Y menu offers Compatibility mode (experimental)." :
            l->support.why);
    else if (!l->external.title && iz_layered_method(l) == IZ_LAYERED_DIRECT)
        layered_note(l, "Set Launch method to Automatic or LayeredFS to choose a donor.");
    else if (!l->folder[0] && !l->nsz && !l->external.title) {
        if (l->archive) layered_request_start(b, self);
        else layered_note(l, "Choosing a donor requires the original ExeFS and a romfs.bin image, a romfs.bin part folder or a romfs folder.");
    } else start_layered_work(b, self, LAYERED_DONORS);
}

static void layered_settings_changed(IzLayeredSession *l) {
    l->fallback_donor = 0;
    l->bits_ok = l->services_ok = false;
    if (l->nsz || l->external.title) {
        l->preview_ready = false;
        memset(&l->preview, 0, sizeof l->preview);
    } else iz_layered_preview(l);
}

#include "archive_prepare.inc"

// USB import can return directly to Mods or via Mod archives and More.
// A new folder can reorder both the displayed list and the saved parent row.
static void finish_mod_refresh(Browser *b) {
    IzLayeredSession *l = &b->layered;
    const LayeredWork *work = &b->layered_work;
    if (!work->result) {
        if (l->screen == IZ_LFS_MODZIP) iz_layered_back(l);
        if (l->message[0]) iz_layered_show(l, IZ_LFS_MESSAGE);
        else layered_note(l, "Could not refresh the mods. Check card access.");
        return;
    }
    const size_t stem = strlen(l->mod_zip) - iz_mod_archive_suffix(l->mod_zip);
    const int count = l->home_catalog ? iz_home_packs_count() : iz_modsets_count();
    int selected = -1;
    for (int i = 0; stem && i < count; ++i) {
        const char *name;
        if (l->home_catalog) {
            const IzHomePackRow pack = iz_home_pack_at(i);
            if (!pack.data || strcmp(pack.data, l->data)) continue;
            name = pack.name;
        } else name = iz_modset_name(i);
        if (strlen(name) == stem && !strncasecmp(name, l->mod_zip, stem)) {
            selected = i;
            break;
        }
    }
    const int cursor = selected >= 0 ? selected : l->home_catalog ? 0 : count + 1;
    if (l->screen != IZ_LFS_MODZIP) {
        l->cursor = cursor;
        return;
    }
    const IzLayeredScreen parent = l->home_catalog ? IZ_LFS_HOME_PACKS : IZ_LFS_MODSETS;
    for (unsigned i = l->history_count; i; --i) {
        IzLayeredPage *page = &l->history[i - 1];
        if (page->screen == IZ_LFS_MODS_MENU) l->mod_focus = selected;
        else if (page->screen == parent) { page->cursor = cursor; break; }
        else break;
    }
    if (work->back_requested) {
        layered_back(b);
        return;
    }
    l->cursor = 0;
    for (int i = 0; i < iz_modarchives_count(); ++i)
        if (!strcmp(l->mod_zip, iz_modarchive_name(i))) { l->cursor = i; break; }
}

static bool update_layered_work(Browser *b, const char *self, u64 keys) {
    LayeredWork *work = &b->layered_work;
    IzLayeredSession *l = &b->layered;
    if (work->action == LAYERED_LAUNCH && layered_user_dialog(b)) return true;
    if ((keys & HidNpadButton_B) && (work->action == LAYERED_BUILD_IMAGE || work->action == LAYERED_DIRECT_INSPECT || work->action == LAYERED_EXTERNAL_CHECK ||
                                    work->action == LAYERED_DELETE_DUPLICATES))
        atomic_store_explicit(&work->stop_preparing,true,memory_order_relaxed);
    const bool retreat = (keys & HidNpadButton_B) && layered_work_can_go_back(work->action) && !work->back_requested;
    if (retreat) work->back_requested = true;
    if (!atomic_load_explicit(&work->finished, memory_order_acquire)) {
        const uint64_t ms = armTicksToNs(armGetSystemTick() - work->started) / UINT64_C(1000000);
        const unsigned seconds = ms/1000;
        mutexLock(&work->progress_lock);
        const bool step = work->phases.count && ms/500 != work->half_seconds;
        if (step) br_work_line(&work->phases,ms,work->visible_stage,sizeof work->visible_stage);
        work->half_seconds = ms/500;
        const bool changed = retreat || step || seconds != work->seconds ||
            (!work->compact_progress && work->progress_changed);
        if (work->progress_changed) {
            work->visible_operations = work->operations;
            strcpy(work->visible_line, work->last_line);
            work->visible_nsp_rate=work->nsp_rate;
        }
        work->progress_changed = false;
        mutexUnlock(&work->progress_lock);
        work->seconds = seconds;
        return changed;
    }
    join_layered_work(work);
    if (work->action==LAYERED_DIRECT_INSPECT && work->nsp.writing) b->transfer_refresh=true;
    b->dialog = DIALOG_LAYERED;
    if (work->action == LAYERED_DONORS && l->checking_donor) {
        l->checking_donor = false;
        return true;
    }
    if (work->action == LAYERED_ENLARGE && work->result == 0) l->preview.small = 0;
    // A completed USB import already changed the card. Finish its refresh
    // and restore focus before processing Back from the archive list.
    if (work->back_requested && work->action != LAYERED_MOD_REFRESH) {
        if (work->action == LAYERED_UPDATE_READ || work->action == LAYERED_DIRECT_INSPECT) { b->dialog = work->previous; return true; }
        if (layered_work_opens_mod_list(work->action)) return true;
        if (work->action == LAYERED_OPEN || (iz_layered_launch_only(l) && l->screen == IZ_LFS_SETTINGS))
            b->dialog = b->layered_parent;
        else if (work->action == LAYERED_DONORS && l->screen == IZ_LFS_CHOOSE_DONOR) layered_back(b);
        else if (work->action == LAYERED_ENLARGE) layered_back(b);
        return true;
    }
    if (work->action==LAYERED_OPEN && b->layered_parent==DIALOG_ARCHIVES) {
        archive_prepare_next(b,self);
        return true;
    }
    switch (work->action) {
        case LAYERED_DELETE_DUPLICATES:
            b->transfer_refresh = true;
            iz_layered_back(l);
            if (b->layered_parent == DIALOG_STORAGE) {
                b->storage_scan = true;
                l->history_count = 0;
                l->screen = IZ_LFS_MESSAGE;
            } else {
                iz_layered_back(l);
                iz_layered_show(l, IZ_LFS_MESSAGE);
            }
            break;
        case LAYERED_IPS:
            b->dialog=DIALOG_IPS;
            break;
        case LAYERED_UPDATE_READ:
        case LAYERED_UPDATE_CHANGE:
            if (work->action == LAYERED_UPDATE_CHANGE && work->result) b->transfer_refresh = true;
#ifdef BR_CARD_UI
            if (work->action==LAYERED_UPDATE_CHANGE) b->content_tags.ips[0]=0;
            char *version=b->content_tags.version, *addons=b->content_tags.dlc;
            if (*b->switch_update_error || *content_menu.error) strcpy(version,"Check files");
            else if (!b->switch_update_enabled) strcpy(version,"Update off");
            else if (*b->switch_update_display_version) snprintf(version,64,"%s",b->switch_update_display_version);
            else if (b->switch_update_version) snprintf(version,64,"Revision %u",b->switch_update_version);
            else strcpy(version,"Base game");
            unsigned enabled=0;
            for (unsigned i=0;i<content_menu.list.count;++i) enabled+=content_menu.list.rows[i].enabled;
            if (*content_menu.error || *b->switch_update_error || content_menu.direct_error) strcpy(addons,"DLC  ·  Check files");
            else if (!content_menu.unlocked) strcpy(addons,"DLC requires an active update");
            else if (content_menu.list.count) snprintf(addons,64,"DLC  ·  %u of %u selected",enabled,(unsigned)content_menu.list.count);
            else strcpy(addons,content_menu.direct ? (content_menu.direct_on?"Direct loader DLC  ·  On":"Direct loader DLC  ·  Off"):"No add-ons found");
#endif
            b->dialog = DIALOG_SWITCH_CONTENT;
            break;
        case LAYERED_DIRECT_INSPECT:
#ifdef IZ_DIRECT_ENGINE
            if (work->entry.arm32 && work->entry.switch1 && !stop_image_work(work) &&
                work->previous != DIALOG_EXTERNAL_GAMES && work->previous != DIALOG_ARCHIVES) {
                // Copy first: open_layered reuses work->path and work->entry.
                char path[sizeof work->path];
                strcpy(path, work->path);
                b->dialog = work->previous;
                b->options_game = work->entry;
                if (b->selected < b->count && b->items[b->selected].title_id == work->entry.title_id &&
                    !strcmp(b->items[b->selected].name, work->entry.name))
                    b->items[b->selected].arm32 = true;
                open_layered(b, self, path, &b->options_game, false);
            } else br_direct_finish(b);
#else
            b->dialog = work->previous;
#endif
            break;
        case LAYERED_DIRECT_BACKUP:
            b->backup_result = work->result;
            b->dialog = DIALOG_SAVE_BACKUP;
            break;
        case LAYERED_RETURN_SNAPSHOT:
            b->return_snapshot_finished = work->result == IZ_SAVE_BACKUP_DONE || work->result == IZ_SAVE_BACKUP_EMPTY;
            b->dialog = DIALOG_RETURN_SNAPSHOT;
            if (b->return_snapshot_automatic && b->return_snapshot_finished) {
                b->dialog = b->return_snapshot_parent;
                b->return_snapshot = (IzReturnSnapshot){0};
                b->return_snapshot_automatic = false;
            }
            break;
        case LAYERED_IMPORT_SAVE:
            iz_layered_back(l);
            iz_layered_show(l, IZ_LFS_MESSAGE);
            break;
        case LAYERED_HISTORY_SAVE:
        case LAYERED_HISTORY_TARGETS:
            b->dialog = work->previous;
            break;
        case LAYERED_BUILD_IMAGE:
            iz_layered_back(l);
            if (work->result) layered_note(l,ui_label("Prepared RomFS verified and ready."));
            else {
                const char *reason = ui_label(l->message);
                if (reason != l->message) snprintf(l->message,sizeof l->message,"%s",reason);
                iz_layered_show(l,IZ_LFS_MESSAGE);
            }
            break;
        case LAYERED_PATCH_CHANGE:
            while ((l->screen==IZ_LFS_PATCH_CONFIRM || l->screen==IZ_LFS_PATCH_DETAIL) && iz_layered_back(l)) {}
            if (l->cursor>=iz_patch_catalog_count()) l->cursor=0;
            if (!work->result) iz_layered_show(l,IZ_LFS_MESSAGE);
            break;
        case LAYERED_PATCH_SOURCE:
            l->source_record = 0;
            iz_layered_show(l, IZ_LFS_PATCH_SOURCE);
            break;
        case LAYERED_PATCH_CATALOG:
            iz_layered_show(l,IZ_LFS_PATCHES);
            l->cursor = 0;
            break;
        case LAYERED_ATMOSPHERE_READ:
            if (l->screen != IZ_LFS_ATMOSPHERE) iz_layered_show(l, IZ_LFS_ATMOSPHERE);
            break;
        case LAYERED_ATMOSPHERE_CHANGE:
            break;
        case LAYERED_MOD_PREPARE:
            if (!work->result) layered_note(l, "Could not read the mod folders or selection.");
            else iz_layered_show(l, IZ_LFS_PREPARE_IMAGE);
            break;
        case LAYERED_MOD_SETS:
            if (!work->result && l->message[0]) iz_layered_show(l, IZ_LFS_MESSAGE);
            else if (!work->result) layered_note(l, "Could not read the mod folders or selection.");
            else {
                if (l->screen == IZ_LFS_MODS_MENU) iz_layered_back(l);
                const bool keep_focus = l->screen == IZ_LFS_MODSETS;
                iz_layered_show(l, IZ_LFS_MODSETS);
                if (!keep_focus || l->cursor >= iz_modsets_count() + 2) l->cursor = 0;
            }
            break;
        case LAYERED_MOD_REFRESH:
            finish_mod_refresh(b);
            break;
        case LAYERED_MOD_PROFILES:
            if (!work->result) layered_note(l, "Could not read the mod profiles.");
            else {
                iz_layered_show(l, IZ_LFS_MODPROFILES);
                l->cursor = 0;
                l->edit_profile_slot = l->profile_slot > 0 ? l->profile_slot : 0;
                l->message[0] = 0;
            }
            break;
        case LAYERED_MOD_INBOX:
            iz_layered_show(l, work->result ? IZ_LFS_MODZIP : IZ_LFS_MESSAGE);
            l->cursor = 0;
            break;
        case LAYERED_HOME_PACKS:
            if (!work->result) iz_layered_show(l, IZ_LFS_MESSAGE);
            else {
                if (l->screen != IZ_LFS_HOME_PACKS) iz_layered_show(l, IZ_LFS_HOME_PACKS);
                l->cursor = 0;
            }
            break;
        case LAYERED_HOME_TITLES:
        case LAYERED_HOME_VERSIONS:
            iz_layered_show(l, work->action == LAYERED_HOME_TITLES ? IZ_LFS_HOME_TITLES : IZ_LFS_HOME_VERSIONS);
            l->cursor = 0;
            l->message[0] = 0;
            if (!work->result) snprintf(l->message, sizeof l->message, "System records could not be read completely. Press X to retry.");
            break;
        case LAYERED_HOME_REVIEW:
            iz_layered_show(l, work->result ? IZ_LFS_HOME_CONFIRM : IZ_LFS_MESSAGE);
            break;
        case LAYERED_HOME_CHANGE:
            iz_layered_back(l);
            if (l->home_catalog && l->cursor >= iz_home_packs_count()) l->cursor = 0;
            if (work->result && l->message[0]) iz_layered_show(l, IZ_LFS_MESSAGE);
            else if (work->result) layered_note(l, l->home_pack.enabled ? "Managed resources removed from the HOME game." : "Managed resources installed. Start the game from HOME to use them.");
            else iz_layered_show(l, IZ_LFS_MESSAGE);
            break;
        case LAYERED_MOD_INSPECT:
            if (work->result) iz_layered_show(l, IZ_LFS_MODZIP_CONFIRM);
            break;
        case LAYERED_MOD_DELETE_REVIEW:
            iz_layered_show(l, work->result ? IZ_LFS_MOD_DELETE : IZ_LFS_MESSAGE);
            break;
        case LAYERED_MOD_DELETE:
            iz_layered_back(l);
            if (work->result) {
                if (!l->mod_removal.archive && l->screen == IZ_LFS_MODS_MENU) iz_layered_back(l);
                l->screen = l->mod_removal.archive ? IZ_LFS_MODZIP : IZ_LFS_MODSETS;
                l->cursor = 0;
                layered_note(l, l->mod_removal.archive ? "The archive was deleted." : "The local mod was deleted.");
            } else iz_layered_show(l, IZ_LFS_MESSAGE);
            break;
        case LAYERED_MOD_INSTALL:
            iz_layered_back(l);
            if (work->result) {
                iz_layered_back(l);
                l->cursor = 0;
                if (l->message[0]) iz_layered_show(l, IZ_LFS_MESSAGE);
                else layered_note(l, "The resource pack was installed.");
            }
            break;
        case LAYERED_RESTORE:
            b->transfer_refresh = true;
            b->dialog = work->previous;
            if (work->result < 0) {
                recovery_interrupted(b, self, l->message);
            } else if (b->recovery_retry) {
                b->recovery_retry = false;
                b->diagnostic_ok = true;
                b->diagnostic_status = ui_label("Donor recovery finished.");
            }
            if (work->result >= 0 && iz_take_return_snapshot_offer(&b->return_snapshot)) {
                open_return_snapshot(b);
                b->return_snapshot_automatic = true;
                start_layered_work(b, self, LAYERED_RETURN_SNAPSHOT);
            }
            break;
        case LAYERED_OPEN:
            if (l->settings_unreadable) break;
            if (!l->settings_only) layered_request_start(b, self);
            else {
                const unsigned selected = b->game_option;
                b->game_option = work->settings_section;
                open_selected_layered_section(b, self);
                b->game_option = selected;
            }
            break;
        case LAYERED_RETURN_CHOICES:
            if (!work->result) {
                iz_return_clear();
                layered_note(l, "Could not read the donor or the library folders for recovery. Check the microSD and try again.");
                break;
            }
            l->screen = IZ_LFS_RETURN_SELECT;
            l->message[0] = 0;
            l->history_count = 0;
            l->cursor = iz_return_suggested() ? 1 : 0;
            break;
        case LAYERED_RETURN_FILES:
            if (work->result < 0 && !strcmp(l->message, IZ_RECOVERY_DONOR_OPEN)) {
                if (iz_return_pending()) {
                    iz_return_clear();
                    b->transfer_refresh = true;
                    recovery_interrupted(b, self, l->message);
                }
                break;
            }
            iz_return_clear();
            b->dialog = b->layered_parent;
            b->transfer_refresh = true;
            notice(b, l->message);
            break;
        case LAYERED_DONORS:
            if (!l->donor_count && work->result > 0) layered_request_start(b, self);
            else show_layered_donors(l);
            break;
        case LAYERED_PREVIEW:
            layered_request_start(b, self);
            break;
        case LAYERED_SPACE:
            iz_layered_show(l, l->space_screen);
            b->dialog = DIALOG_LAYERED;
            break;
        case LAYERED_ENLARGE:
            if (work->result == 0) start_layered_work(b, self, l->external.title ? LAYERED_EXTERNAL_CHECK : LAYERED_LAUNCH);
            else layered_launch_error(l);
            break;
        case LAYERED_EXTERNAL_CHECK:
            if (atomic_load_explicit(&work->stop_preparing, memory_order_relaxed) || work->result == ECANCELED) {
                b->dialog = b->layered_parent;
            } else if (work->result) {
                if (work->result == ENOTRECOVERABLE && !l->external_endpoint[0])
                    snprintf(l->message, sizeof l->message, "%s", IZ_EXTERNAL_USB_RESTART);
                else
                    snprintf(l->message, sizeof l->message, "External game unavailable or changed (%s). Reconnect and select it again.",
                             strerror(work->result));
                layered_launch_error(l);
            } else {
                start_layered_work(b, self, work->check_before_resize ? LAYERED_ENLARGE : LAYERED_LAUNCH);
            }
            break;
        case LAYERED_LAUNCH:
            if (work->result < 0 || work->result == 0 || work->result == 1 || work->result == 5 || work->result == 7)
                l->fallback_donor = 0;
            if (l->preview.content_changed && b->layered_parent == DIALOG_NUP_PREPARE) {
                b->nup_success = b->nup_existing = false;
                b->nup_check_retry = true;
                snprintf(b->nup_message, sizeof b->nup_message, "%s", l->message);
            }
            if (work->result < 0 && !l->preview.content_changed && l->preview.choose_again) {
                choose_another_donor(b, self, l->message);
                break;
            }
            if (work->result == 0 || work->result == 1) layered_end_clean(l);
            switch (work->result) {
                case 0: b->layered_exit = b->exit_requested = true; break;
                case 1: iz_layered_show(l, IZ_LFS_MESSAGE); break;  // Prepared for launch from HOME.
                case 2: iz_layered_show(l, IZ_LFS_CONFIRM_SAVE); break;
                case 3: iz_layered_show(l, IZ_LFS_CONFIRM_BITS); break;
                case 4: iz_layered_show(l, IZ_LFS_CONFIRM_SERVICES); break;
                case 6: iz_layered_show(l, IZ_LFS_CONFIRM_ROUTE); break;
                case 7:
                    layered_end_clean(l);
                    l->bits_ok = l->services_ok = false;
                    b->dialog = b->layered_parent;
                    notice(b, "Launch canceled. Files restored.");
                    break;
                case 5:
                    l->return_donor = l->preview.return_donor;
                    start_layered_work(b, self, LAYERED_RETURN_CHOICES);
                    break;
                default: layered_launch_error(l); break;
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
            if (!iz_layered_row_visible(l, row)) continue;
            l->cursor = row;
            break;
        }
        return;
    }
    if ((keys & HidNpadButton_L) && l->screen == IZ_LFS_SETTINGS && !l->nsz && !l->external.title) {
        if (iz_layered_settings_load(l->settings_root, &l->defaults) == IZ_CONFIG_ERROR) {
            layered_note(l, "Could not read the library defaults. Check layered.cfg on the microSD.");
            return;
        }
        l->defaults.gpu_mib = 0;  // Graphics overrides belong to a single game.
        iz_layered_show(l, IZ_LFS_DEFAULTS);
        l->cursor = 0;
        return;
    }
    const int step = keys & (HidNpadButton_Left | HidNpadButton_StickLLeft) ? -1 :
        keys & (HidNpadButton_Right | HidNpadButton_StickLRight | HidNpadButton_A) ? 1 : 0;
    if (!step || !iz_layered_row_visible(l, l->cursor)) return;
    IzLayeredSettings *s = &l->settings;
    switch (l->cursor) {
        case IZ_LAYERED_SAVED_DATA_ROW:
            if (keys & HidNpadButton_A) {
                iz_layered_show(l, IZ_LFS_SAVED_DATA);
                l->cursor = IZ_LAYERED_SLOT_ROW;
            }
            return;
        case IZ_LAYERED_STANDIN_ROW: {
            if (l->metadata.kind == 4) {
                if (l->external.title) return;
                s->overlay32 = !s->overlay32;
                break;
            }
            const bool enabled = !iz_layered_standin_on(l);
            s->standin = enabled == iz_layered_standin_default(l) ? IZ_STANDIN_AUTO :
                         enabled ? IZ_STANDIN_ON : IZ_STANDIN_OFF;
            break;
        }
        case IZ_LAYERED_SD_ROW:
            if (!iz_layered_standin_on(l)) return;
            s->sdsaves = !s->sdsaves;
            break;
        case IZ_LAYERED_METHOD_ROW:
            if (l->nsz) return;
            s->method = (s->method + step + 3) % 3;
            break;
        case IZ_LAYERED_DONOR_ROW:
            if (keys & HidNpadButton_A) layered_pick_donor(b, self);
            return;
        case IZ_LAYERED_SLOT_ROW:
            if (l->profile_slot > 0) { layered_note(l, "This slot is bound to the active mod selection. Apply a profile set to Game setting to use the usual slot."); return; }
            s->slot = (s->slot + step + 8) % 9 + 1;
            if (iz_layered_switch2_session(l)) {
                const IzSettingsDraft *start=&l->edits.saves;
                const bool original=start->active && start->settings.slot==s->slot;
                s->slot_selected = original ? start->settings.slot_selected : true;
                l->automatic_slot_from = original ? start->automatic_slot_from : 0;
            }
            break;
        case IZ_LAYERED_SELF_ROW: s->self = !s->self; break;
        case IZ_LAYERED_SELF_SLOT_ROW: s->self_slot = (s->self_slot + step + 10) % 10; break;
        case IZ_LAYERED_GPU_ROW: {
            static const unsigned choices[] = {0, 32, 48, 64, 96, 128, 192, 256, 384, 512};
            unsigned next = 0;
            if (iz_gpu_override_available(&l->support)) {
                if (step < 0 && !s->gpu_mib) next = 512;
                for (unsigned i = 1; i < sizeof choices / sizeof choices[0]; ++i) {
                    if (step > 0 && choices[i] > s->gpu_mib) { next = choices[i]; break; }
                    if (step < 0 && choices[i] < s->gpu_mib) next = choices[i];
                }
            }
            s->gpu_mib = next;
            if (!iz_layered_row_visible(l, IZ_LAYERED_GPU_ROW))
                l->cursor = l->external.title ? IZ_LAYERED_DONOR_ROW : IZ_LAYERED_ROMFS_ROW;
            break;
        }
        case IZ_LAYERED_ROMFS_ROW: s->whole = !s->whole; break;
        case IZ_LAYERED_ASK_ROW:
            if (l->nsz) return;
            s->ask = !s->ask;
            break;
        case IZ_LAYERED_NGC_ROW: s->ngc = !s->ngc; break;
        case IZ_LAYERED_PATCHES_ROW:
            if (keys & HidNpadButton_A) start_layered_work(b, self, LAYERED_PATCH_CATALOG);
            return;
        case IZ_LAYERED_MODS_ROW:
            if (!(keys & HidNpadButton_A)) return;
            if (!l->data[0] || !l->id) layered_note(l, "Import the game first to configure its mod sets.");
            else start_layered_work(b, self, LAYERED_MOD_SETS);
            return;
        case IZ_LAYERED_IMPORT_ROW:
            if (keys & HidNpadButton_A) iz_layered_show(l, IZ_LFS_CONFIRM_IMPORT);
            return;
        case IZ_LAYERED_KEEP_ROW:
            if (l->id) l->keep_prepared = !l->keep_prepared;
            return;
        case IZ_LAYERED_START_ROW:
            if (!(keys & HidNpadButton_A)) return;
            if (host_blocks_game(b, &b->layered_entry)) {
                show_switch2_host_required(b, l->name);
                return;
            }
            if (l->data[0] && !save_layered_options(b)) {
                layered_note(l, "Could not save the launch settings.");
                return;
            }
            layered_request_start(b, self);
            return;
    }
    if (l->cursor != IZ_LAYERED_ASK_ROW) layered_settings_changed(l);
}

static void open_selected_layered_section(Browser *b, const char *self) {
    IzLayeredSession *l = &b->layered;
    if (!l->settings_only || l->screen != IZ_LFS_SETTINGS) return;
    // Keep the standalone and external settings complete. Only remove a
    // shortcut when the parent menu can open this exact title's editor.
    const Entry *game=&b->options_game;
    l->separate_mods = l->id && l->id==game->title_id && game_option_available(game,GAME_OPTION_MODS);
    l->separate_saves = l->id && l->id==game->title_id &&
        (b->options_from_layered || game->switch1 || game->nup || game->layered_only || has_save_shortcut(b));
    if (b->game_option == GAME_OPTION_LAUNCH) {
        l->cursor = iz_layered_row_visible(l, IZ_LAYERED_METHOD_ROW) ? IZ_LAYERED_METHOD_ROW : IZ_LAYERED_DONOR_ROW;
        return;
    }
    if (b->game_option == GAME_OPTION_SAVES) {
        l->history_count = 0;
        l->screen = IZ_LFS_SAVED_DATA;
        l->cursor = IZ_LAYERED_SLOT_ROW;
        return;
    }
    if (b->game_option != GAME_OPTION_MODS) return;
    l->history_count = 0;
    l->screen = IZ_LFS_MODSETS;
    l->cursor = 0;
    l->mods_loaded = false;
    start_layered_work(b, self, LAYERED_MOD_SETS);
}

static void open_home_catalog(Browser *b, const char *self) {
    IzLayeredSession *l = &b->layered;
    b->layered_parent = b->dialog;
    b->layered_options.active = false;
    if (l->external.title) {
        l->external = (IzExternalGame){0};
        l->external_grant = (IzPathHost){0};
        l->external_endpoint[0] = 0;
        l->support.confirmed_paths = l->paths_grant.pid != 0;
    }
    l->home_catalog = true;
    l->history_count = 0;
    l->screen = IZ_LFS_HOME_TITLES;
    l->cursor = 0;
    l->nsz = l->prepared_switch1 = false;
    l->settings_only = true;
    l->clean_once = false;
    l->name[0] = l->message[0] = 0;
    b->dialog = DIALOG_LAYERED;
    start_layered_work(b, self, LAYERED_HOME_TITLES);
}

static void open_mod_upload(Browser *b) {
    if (!save_mod_edits(&b->layered)) return;
    iz_layered_show(&b->layered, IZ_LFS_MOD_UPLOAD);
    b->layered.cursor = 0;
}

static void open_mod_inbox(Browser *b, const char *self) {
    start_layered_work(b, self, LAYERED_MOD_INBOX);
}

static bool layered_recovery_action(Browser *b, const char *self, u64 keys) {
    IzLayeredSession *l = &b->layered;
    const bool route = l->screen == IZ_LFS_CONFIRM_ROUTE;
    if (!route && l->screen != IZ_LFS_DONOR_ERROR && l->screen != IZ_LFS_GAME_ERROR) return false;
    if (!b->layered_entry.name[0]) return false;
    if ((keys & HidNpadButton_Y) && layered_error_can_play_direct(b)) {
        nup_play_direct_once(b, self);
    } else if ((keys & HidNpadButton_R) && (route || l->path[0])) {
        l->fallback_donor = 0;
        b->options_game = layered_game(b);
        b->layered_recovery_tools = true;
        open_diagnostics(b, true);
        b->diagnostic = route ? DIAG_SUPPORT : DIAG_PREPARE;
        update_diagnostics(b, self, HidNpadButton_A);
    } else if ((keys & HidNpadButton_ZL) && l->id) {
        l->fallback_donor = 0;
        b->options_game = layered_game(b);
        b->layered_recovery_tools = true;
        open_save_history_at(b, self, 0);
    } else if ((keys & HidNpadButton_ZR) && !route && l->support.usable && !l->preview.content_changed &&
               iz_layered_method(l) != IZ_LAYERED_DIRECT && l->folder[0]) {
        layered_end_clean(l);
        l->fallback_donor = 0;
        l->bits_ok = l->services_ok = l->preview_ready = false;
        iz_layered_show(l, IZ_LFS_CLEAN_CONFIRM);
    } else if ((keys & HidNpadButton_L) && route && l->nsz && l->support.usable) {
        l->fallback_donor = 0;
        l->bits_ok = l->services_ok = l->preview_ready = false;
        choose_another_donor(b, self, l->preview.save_reason);
    } else return false;
    return true;
}

static bool update_layered(Browser *b, const char *self, u64 keys) {
    IzLayeredSession *l = &b->layered;
    const bool launch = iz_layered_launch_only(l);
#ifdef IZ_DIRECT_ENGINE
    if (l->screen == IZ_LFS_CHOOSE_DIRECT) return br_direct_choice(b, keys);
#endif
    if (l->screen == IZ_LFS_MODZIP && (keys & HidNpadButton_Y)) { open_mod_upload(b); return true; }
    if (l->screen == IZ_LFS_EXTRACTING) {
        if (keys & HidNpadButton_B) l->cancel_unpack = true;
        const bool dirty = iz_layered_update_unpack(l, self, l->cancel_unpack);
        if (l->screen == IZ_LFS_EXTRACTING) return dirty;
        const IzLayeredScreen result = l->screen;
        appletSetAutoSleepDisabled(false);
        b->transfer_refresh = true;
        const bool pick_donor = l->pick_after_measure;
        l->pick_after_measure = false;
        if (l->history_count && l->history[l->history_count - 1].screen == IZ_LFS_ARCHIVE_RECOVERY)
            --l->history_count;
        if (l->cancel_unpack && (l->extraction.cancelled || result == IZ_LFS_SETTINGS)) {
            if (l->extraction.cancelled) notice(b, l->message);
            else if (l->extraction.finished) notice(b, "The prepared copy is ready.");
            l->replace_confirmed = false;
            if (b->layered_parent==DIALOG_ARCHIVES) b->dialog=DIALOG_ARCHIVES;
            else layered_back(b);
            return true;
        }
        iz_layered_back(l);
        if (result == IZ_LFS_ARCHIVE_RECOVERY) iz_layered_show(l, IZ_LFS_ARCHIVE_RECOVERY);
        else if (result == IZ_LFS_MESSAGE) layered_launch_error(l);
        else if (b->layered_parent==DIALOG_ARCHIVES) {
            l->history_count=0;
            l->screen=IZ_LFS_SETTINGS;
            archive_prepare_next(b,self);
        }
        else if (pick_donor && l->import_bytes) layered_pick_donor(b, self);
        else {
            if (l->screen == IZ_LFS_EXTRACT || l->screen == IZ_LFS_CONFIRM_COPY) iz_layered_back(l);
            if (!l->settings_only) layered_request_start(b, self);
        }
        return true;
    }
    if (l->screen == IZ_LFS_RETURN_SELECT || l->screen == IZ_LFS_RETURN_CONFIRM) {
        if (!keys) return false;
        if (keys & HidNpadButton_B) {
            if (l->screen == IZ_LFS_RETURN_CONFIRM) l->screen = IZ_LFS_RETURN_SELECT;
            else { iz_return_clear(); b->dialog = b->layered_parent; }
        } else if (l->screen == IZ_LFS_RETURN_CONFIRM) {
            if (keys & HidNpadButton_A) start_layered_work(b, self, LAYERED_RETURN_FILES);
        } else if ((keys & grid_up) && l->cursor > 0) --l->cursor;
        else if ((keys & grid_down) && (size_t)l->cursor < iz_return_count()) ++l->cursor;
        else if (keys & HidNpadButton_A) {
            l->return_new = l->cursor == 0;
            if (l->return_new) {
                char name[128] = {0};
                SwkbdConfig keyboard;
                if (R_FAILED(swkbdCreate(&keyboard, 0))) { snprintf(l->message, sizeof l->message, "Could not open the folder name keyboard."); return true; }
                swkbdConfigMakePresetDefault(&keyboard);
                swkbdConfigSetHeaderText(&keyboard, "Name the new game folder");
                Result rc = swkbdShow(&keyboard, name, sizeof name);
                swkbdClose(&keyboard);
                if (R_FAILED(rc) || !*name) return true;
                if (!iz_return_new_home(name, l->return_home)) {
                    snprintf(l->message, sizeof l->message, "Choose an unused folder name without path separators.");
                    return true;
                }
            } else {
                const char *choice = iz_return_choice((size_t)l->cursor - 1);
                if (!choice) return true;
                snprintf(l->return_home, sizeof l->return_home, "%s", choice);
            }
            l->message[0] = 0;
            l->screen = IZ_LFS_RETURN_CONFIRM;
        }
        return true;
    }
    if ((keys & HidNpadButton_B) || ((l->screen == IZ_LFS_MESSAGE || l->screen == IZ_LFS_GAME_ERROR) && (keys & HidNpadButton_A))) {
        if (b->layered_parent==DIALOG_ARCHIVES && l->settings_only) {
            b->dialog=DIALOG_ARCHIVES;
            return true;
        }
        if (l->screen == IZ_LFS_MODSETS && !save_mod_edits(l)) return true;
        if (l->screen == IZ_LFS_MODFILES) cancel_modfiles_read(&b->mod_files);
        l->fallback_donor = 0;
        if (l->screen == IZ_LFS_DONOR_ERROR) b->dialog = b->layered_parent;
        else layered_back(b);
        return true;
    }
    if (layered_recovery_action(b, self, keys)) return true;
    if (l->screen == IZ_LFS_HOME_TITLES || l->screen == IZ_LFS_HOME_VERSIONS || l->screen == IZ_LFS_HOME_PACKS) {
        const bool games = l->screen == IZ_LFS_HOME_TITLES;
        const bool versions = l->screen == IZ_LFS_HOME_VERSIONS;
        const int count = games ? iz_home_titles_count() : versions ? iz_home_versions_count() : iz_home_packs_count();
        if ((keys & grid_up) && l->cursor > 0) --l->cursor;
        else if ((keys & grid_down) && l->cursor + 1 < count) ++l->cursor;
        else if (keys & HidNpadButton_X) {
            start_layered_work(b, self, games ? LAYERED_HOME_TITLES : versions ? LAYERED_HOME_VERSIONS : LAYERED_HOME_PACKS);
        } else if ((keys & HidNpadButton_A) && count) {
            l->message[0] = 0;
            if (games) {
                const IzHomeTitle *title = iz_home_title_at(l->cursor);
                l->home_application = title->id;
                snprintf(l->name, sizeof l->name, "%s", title->name);
                start_layered_work(b, self, LAYERED_HOME_VERSIONS);
            } else if (versions) {
                if (!iz_home_version_current(l->cursor)) {
                    layered_note(l, iz_home_versions_have_base() ? "HOME loads the current installed revision for its Program ID. Select a current entry." :
                        "No installed base game was reported. Check the game or card and refresh the revisions.");
                } else {
                    l->home_revision = *iz_home_version_at(l->cursor);
                    start_layered_work(b, self, LAYERED_HOME_PACKS);
                }
            } else start_layered_work(b, self, LAYERED_HOME_REVIEW);
        } else if (!games && !versions && (keys & HidNpadButton_Minus)) {
            open_mod_inbox(b, self);
        }
        return keys != 0;
    }
    if (l->screen == IZ_LFS_PATCHES) {
        const int count = iz_patch_catalog_count();
        if ((keys & grid_up) && l->cursor > 0) --l->cursor;
        else if ((keys & grid_down) && l->cursor+1 < count) ++l->cursor;
        else if ((keys & HidNpadButton_A) && count) iz_layered_show(l,IZ_LFS_PATCH_DETAIL);
        else if (keys & HidNpadButton_X) start_layered_work(b,self,LAYERED_PATCH_CATALOG);
        return keys != 0;
    }
    if (l->screen == IZ_LFS_PATCH_SOURCE) {
        if ((keys & grid_up) && l->source_record > 0) --l->source_record;
        else if ((keys & grid_down) && l->source_record + 1 < iz_patch_source_count()) ++l->source_record;
        else if (keys & HidNpadButton_X) start_layered_work(b, self, LAYERED_PATCH_SOURCE);
        return keys != 0;
    }
    if (l->screen == IZ_LFS_PATCH_DETAIL) {
        if (keys & HidNpadButton_Y) start_layered_work(b, self, LAYERED_PATCH_SOURCE);
        else if ((keys & HidNpadButton_X) && iz_patch_catalog_can_toggle(l->cursor))
            iz_layered_show(l,IZ_LFS_PATCH_CONFIRM);
        return keys != 0;
    }
    if (l->screen == IZ_LFS_PATCH_CONFIRM) {
        if (keys & HidNpadButton_A) start_layered_work(b,self,LAYERED_PATCH_CHANGE);
        return keys != 0;
    }
    if (l->screen == IZ_LFS_MODS_MENU) {
        if ((keys & grid_up) && l->cursor > 0) --l->cursor;
        else if ((keys & grid_down) && l->cursor + 1 < IZ_MODS_MENU_COUNT) ++l->cursor;
        else if (keys & HidNpadButton_A) {
            switch (l->cursor) {
                case IZ_MODS_HOME:
                    if (l->mods_loaded && l->mod_focus >= 0 && l->mod_focus < iz_modsets_count())
                        start_layered_work(b, self, LAYERED_HOME_REVIEW);
                    break;
                case IZ_MODS_DELETE:
                    if (l->mods_loaded && l->mod_focus >= 0 && l->mod_focus < iz_modsets_count() &&
                        !iz_modset_missing(l->mod_focus)) {
                        if (strlen(iz_modset_name(l->mod_focus)) >= sizeof l->mod_removal.name) {
                            layered_note(l, "The selected mod name is too long for this operation.");
                            break;
                        }
                        snprintf(l->mod_removal.name, sizeof l->mod_removal.name, "%s", iz_modset_name(l->mod_focus));
                        l->mod_removal.archive = false;
                        start_layered_work(b, self, LAYERED_MOD_DELETE_REVIEW);
                    }
                    break;
                case IZ_MODS_SETS: start_layered_work(b, self, LAYERED_MOD_SETS); break;
                case IZ_MODS_ATMOSPHERE: start_layered_work(b, self, LAYERED_ATMOSPHERE_READ); break;
                case IZ_MODS_IMPORT: open_mod_inbox(b, self); break;
                case IZ_MODS_PROFILES: start_layered_work(b, self, LAYERED_MOD_PROFILES); break;
                case IZ_MODS_PATCHES: start_layered_work(b, self, LAYERED_PATCH_CATALOG); break;
                case IZ_MODS_CLEAN: iz_layered_show(l, IZ_LFS_CLEAN_CONFIRM); break;
                case IZ_MODS_PREPARE:
                    if (lfs_in_place()) layered_note(l, ui_label("Finish recovery of the previous game first."));
                    else if (!l->folder[0]) layered_note(l, ui_label("Prepare the game on microSD first."));
                    else start_layered_work(b, self, LAYERED_MOD_PREPARE);
                    break;
            }
        }
        return keys != 0;
    }
    if (l->screen == IZ_LFS_MODSETS && !l->mods_loaded) {
        if (keys & HidNpadButton_X) start_layered_work(b, self, LAYERED_MOD_SETS);
        return keys != 0;
    }
    if (l->screen == IZ_LFS_MODSETS && (keys & HidNpadButton_Plus)) {
        start_layered_work(b, self, LAYERED_ATMOSPHERE_READ);
        return true;
    }
    if (l->screen == IZ_LFS_ATMOSPHERE) {
        if ((keys & HidNpadButton_A) && l->atmosphere.program)
            start_layered_work(b, self, LAYERED_ATMOSPHERE_CHANGE);
        else if (keys & HidNpadButton_X) start_layered_work(b, self, LAYERED_ATMOSPHERE_READ);
        return keys != 0;
    }
    if (l->screen == IZ_LFS_MODSETS && !l->external.title && (keys & HidNpadButton_StickR)) {
        if (lfs_in_place()) layered_note(l,ui_label("Finish recovery of the previous game first."));
        else if (!l->folder[0]) layered_note(l,ui_label("Prepare the game on microSD first."));
        else iz_layered_show(l,IZ_LFS_PREPARE_IMAGE);
        return true;
    }
    if (l->screen == IZ_LFS_PREPARE_IMAGE) {
        if (keys & HidNpadButton_A) {
            if (iz_modsets_save()) start_layered_work(b,self,LAYERED_BUILD_IMAGE);
            else layered_note(l,"Could not save your mod set selection.");
        }
        return keys != 0;
    }
    if (l->screen == IZ_LFS_MODSETS && !l->external.title && (keys & HidNpadButton_StickL) && l->cursor < iz_modsets_count()) {
        if (save_mod_edits(l)) start_layered_work(b, self, LAYERED_HOME_REVIEW);
        return true;
    }
    if (l->screen == IZ_LFS_HOME_CONFIRM) {
        if (keys & HidNpadButton_A) start_layered_work(b, self, LAYERED_HOME_CHANGE);
        return keys != 0;
    }
    if (l->screen == IZ_LFS_MODSETS && (keys & HidNpadButton_Minus)) {
        if (!save_mod_edits(l)) return true;
        open_mod_inbox(b, self);
        return true;
    }
    if (l->screen == IZ_LFS_MOD_DELETE) {
        if (keys & HidNpadButton_A) start_layered_work(b, self, LAYERED_MOD_DELETE);
        return keys != 0;
    }
    if (l->screen == IZ_LFS_MODZIP || l->screen == IZ_LFS_MODZIP_CONFIRM) {
        if (l->screen == IZ_LFS_MODZIP_CONFIRM) {
            if (keys & HidNpadButton_A) start_layered_work(b, self, LAYERED_MOD_INSTALL);
        } else if ((keys & HidNpadButton_X) && iz_modarchives_count()) {
            snprintf(l->mod_removal.name, sizeof l->mod_removal.name, "%s", iz_modarchive_name(l->cursor));
            l->mod_removal.archive = true;
            start_layered_work(b, self, LAYERED_MOD_DELETE_REVIEW);
        } else if ((keys & grid_up) && l->cursor) --l->cursor;
        else if ((keys & grid_down) && l->cursor+1 < iz_modarchives_count()) ++l->cursor;
        else if ((keys & HidNpadButton_A) && iz_modarchives_count()) {
            snprintf(l->mod_zip, sizeof l->mod_zip, "%s", iz_modarchive_name(l->cursor));
            start_layered_work(b, self, LAYERED_MOD_INSPECT);
        }
        return keys != 0;
    }
    if ((l->screen == IZ_LFS_MODSETS || (l->screen == IZ_LFS_SETTINGS && l->cursor == IZ_LAYERED_MODS_ROW))
        && !l->external.title && (keys & HidNpadButton_ZR)) {
        if (l->screen == IZ_LFS_MODSETS && !save_mod_edits(l)) return true;
        iz_layered_show(l, IZ_LFS_CLEAN_CONFIRM);
        return true;
    }
    if (l->screen == IZ_LFS_CLEAN_CONFIRM) {
        if (keys & HidNpadButton_A) {
            if (!l->support.usable || iz_layered_method(l) == IZ_LAYERED_DIRECT) {
                layered_note(l, "This action needs an active LayeredFS launch method.");
            } else {
                l->clean_was_settings = l->settings_only; l->settings_only = false;
                l->clean_once = true; l->preview_ready = false;
                layered_request_start(b, self);
            }
        }
        return keys != 0;
    }
    if (l->screen == IZ_LFS_MODSETS && (keys & HidNpadButton_ZL)) {
        if (!save_mod_edits(l)) return true;
        start_layered_work(b, self, LAYERED_MOD_PROFILES);
        return true;
    }
    if (l->screen == IZ_LFS_MODPROFILES) {
        if ((keys & grid_up) && l->cursor) --l->cursor;
        else if ((keys & grid_down) && l->cursor < iz_modprofiles_count()) ++l->cursor;
        else if (keys & (HidNpadButton_L | HidNpadButton_R))
            l->edit_profile_slot = (l->edit_profile_slot + ((keys & HidNpadButton_R) ? 1 : 9)) % 10;
        else if ((keys & HidNpadButton_ZR) && l->profile_slot > 0) {
            if (iz_modsets_unbind()) {
                l->profile_slot = 0; layered_settings_changed(l);
                snprintf(l->message, sizeof l->message, "Current selection saved with the game slot setting.");
            } else snprintf(l->message, sizeof l->message, "Could not save this selection.");
        }
        else if (l->cursor && (keys & HidNpadButton_X)) iz_layered_show(l, IZ_LFS_MODPROFILE_REPLACE);
        else if (l->cursor && (keys & HidNpadButton_Y)) iz_layered_show(l, IZ_LFS_MODPROFILE_DELETE);
        else if (keys & HidNpadButton_A) {
            if (l->cursor) {
                if (iz_modprofile_apply(l->cursor - 1)) {
                    l->profile_slot = iz_modsets_edit_binding();
                    layered_settings_changed(l);
                    iz_layered_back(l); l->cursor = 0;
                } else snprintf(l->message, sizeof l->message, "Could not apply this profile. Check every named mod folder and card access.");
            } else {
                char name[65] = {0};
                SwkbdConfig keyboard;
                if (R_FAILED(swkbdCreate(&keyboard, 0))) { snprintf(l->message, sizeof l->message, "Could not open the name keyboard."); return true; }
                swkbdConfigMakePresetDefault(&keyboard);
                swkbdConfigSetHeaderText(&keyboard, "Name this RomFS profile");
                Result rc = swkbdShow(&keyboard, name, sizeof name);
                swkbdClose(&keyboard);
                if (R_SUCCEEDED(rc) && name[0]) {
                    const bool ok = iz_modprofile_save(name, l->edit_profile_slot, false);
                    snprintf(l->message, sizeof l->message, "%s", ok ? "Profile saved." : "Choose an unused card-safe name and check free space.");
                }
            }
        }
        return keys != 0;
    }
    if (l->screen == IZ_LFS_MODPROFILE_DELETE || l->screen == IZ_LFS_MODPROFILE_REPLACE) {
        if (keys & HidNpadButton_A) {
            bool ok = l->screen == IZ_LFS_MODPROFILE_DELETE ? iz_modprofile_delete(l->cursor-1) :
                iz_modprofile_save(iz_modprofile_name(l->cursor-1), l->edit_profile_slot, true);
            iz_layered_back(l);
            l->cursor = 0;
            snprintf(l->message, sizeof l->message, "%s", ok ? "Profiles updated." : "Could not update this profile.");
        }
        return keys != 0;
    }
    if (l->screen == IZ_LFS_MODSETS && !l->external.title && (keys & HidNpadButton_Y)) {
        if (!save_mod_edits(l)) return true;
        l->mod_focus = l->cursor;
        iz_layered_show(l, IZ_LFS_MODS_MENU);
        l->cursor = IZ_MODS_IMPORT;
        return true;
    }
    if (l->screen == IZ_LFS_CHOOSE_DONOR && (keys & HidNpadButton_X) &&
        iz_layered_full_donors(l) && br_donor_focus(l) >= 0) {
        l->checking_donor = true;
        start_layered_work(b, self, LAYERED_DONORS);
        if (!b->layered_work.active) l->checking_donor = false;
        return true;
    }
    if (l->screen == IZ_LFS_MODSETS && (keys & HidNpadButton_X)) {
        if (l->cursor < iz_modsets_count()) {
            request_modfiles(&b->mod_files, l->data, l->cursor);
            iz_layered_show(l, IZ_LFS_MODFILES);
            l->cursor = 0;
        } else if (l->cursor == iz_modsets_count()) start_layered_work(b, self, LAYERED_ATMOSPHERE_READ);
        return true;
    }
    if ((keys & HidNpadButton_Y) && b->layered_entry.name[0]) {
        if (b->layered_parent == DIALOG_OPTIONS && !b->layered_options.active) return false;
        if (iz_layered_mod_screen(l->screen) && !save_mod_edits(l)) return true;
        cancel_modfiles_read(&b->mod_files);
        if (b->layered_options.active) close_layered_options_editor(b);
        else open_layered_game_options(b);
        return true;
    }
    if (!keys) return false;
    const bool accept = keys & HidNpadButton_A;
    if (accept && layered_donor_confirmation(l->screen) && !l->preview_ready) {
        while (layered_donor_confirmation(l->screen) && iz_layered_back(l)) {}
        if (launch) layered_request_start(b, self);
        else {
            iz_layered_show(l, IZ_LFS_SETTINGS);
            l->cursor = IZ_LAYERED_START_ROW;
        }
        return true;
    }
    switch (l->screen) {
        case IZ_LFS_MOD_UPLOAD:
            if (keys & grid_up) { if (l->cursor) --l->cursor; }
            else if (keys & grid_down) { if (l->cursor<2) ++l->cursor; }
            else if (accept) {
                if (!l->cursor) b->mod_usb_requested = true;
                else {
                    iz_layered_back(l);
                    b->mod_transfer_requested = true;
                }
            }
            break;
        case IZ_LFS_DONOR_ERROR:
            if (accept) {
                iz_layered_back(l);
                choose_another_donor(b, self, l->message);
            }
            break;
        case IZ_LFS_SETTINGS: case IZ_LFS_SAVED_DATA:
            layered_settings_input(b, self, keys);
            break;
        case IZ_LFS_MODFILES: {
            ModFilesReader *reader = &b->mod_files;
            const IzModFiles *files = reader->result;
            if ((keys & HidNpadButton_X) && (files || reader->unavailable)) {
                request_modfiles(reader, l->data, reader->row);
                l->cursor = 0;
                break;
            }
            if (!files) break;
            if (accept && *iz_modfiles_about(files)) { layered_note(l, iz_modfiles_about(files)); break; }
            if ((keys & grid_up) && l->cursor > 0) --l->cursor;
            if ((keys & grid_down) && l->cursor + 1 < iz_modfiles_count(files)) ++l->cursor;
            break;
        }
        case IZ_LFS_MODSETS:
            if ((keys & (HidNpadButton_L | HidNpadButton_R)) && l->cursor < iz_modsets_count()) {
                l->cursor = iz_modset_move(l->cursor, (keys & HidNpadButton_R) ? 1 : -1);
                break;
            }
            if (keys & (HidNpadButton_Left | HidNpadButton_Right | grid_up | grid_down))
                l->cursor = iz_content_move(l->cursor, iz_modsets_count() + 2,
                (keys & HidNpadButton_Right) ? 1 : (keys & HidNpadButton_Left) ? -1 : 0,
                (keys & grid_down) ? 1 : (keys & grid_up) ? -1 : 0);
            else if (accept && l->cursor >= 0 && l->cursor < iz_modsets_count()) iz_modset_toggle(l->cursor);
            else if (accept && l->cursor == iz_modsets_count()) {
                if (l->atmosphere.program)
                    start_layered_work(b, self, LAYERED_ATMOSPHERE_CHANGE);
            } else if (accept && l->cursor == iz_modsets_count() + 1) {
                open_mod_upload(b);
            }
            break;
        case IZ_LFS_DUPLICATES:
            if ((keys & grid_up) && b->duplicate_cursor) --b->duplicate_cursor;
            else if ((keys & grid_down) && b->duplicate_cursor + 1 < b->duplicate_count) ++b->duplicate_cursor;
            else if (accept && b->duplicate_count) {
                Duplicate *d = &b->duplicates[b->duplicate_cursor];
                d->marked = !d->marked;
                if (d->marked) ++b->duplicate_marked;
                else --b->duplicate_marked;
            } else if ((keys & HidNpadButton_X) && b->duplicate_marked) iz_layered_show(l, IZ_LFS_DELETE_DUPLICATES);
            break;
        case IZ_LFS_CONFIRM_DUPLICATES:
            if (accept) iz_layered_show(l, IZ_LFS_DELETE_DUPLICATES);
            break;
        case IZ_LFS_DELETE_DUPLICATES:
            if (keys & HidNpadButton_X) start_layered_work(b, self, LAYERED_DELETE_DUPLICATES);
            break;
        case IZ_LFS_CONFIRM_IMPORT:
            if (accept) start_layered_work(b, self, LAYERED_IMPORT_SAVE);
            break;
        case IZ_LFS_DEFAULTS:
            if (keys & HidNpadButton_ZR) {
                open_duplicates(b);
                break;
            }
            if (keys & grid_up) l->cursor = 0;
            else if (keys & grid_down) l->cursor = 1;
            else if (accept) {
                if (!l->cursor) l->defaults.method = (l->defaults.method + 1) % 3;
                else l->defaults.whole = !l->defaults.whole;
            }
            break;
        case IZ_LFS_CHOOSE_DONOR: {
            const int offset = iz_layered_donor_modes(l);
            if ((keys & grid_up) && l->cursor > 0) --l->cursor;
            else if ((keys & grid_down) && l->cursor + 1 < l->donor_count + offset) ++l->cursor;
            else if (iz_layered_full_donors(l) && (keys & HidNpadButton_AnyLeft) && l->cursor >= 9)
                l->cursor -= 9;
            else if (iz_layered_full_donors(l) && (keys & HidNpadButton_AnyRight) &&
                     (l->cursor / 9 + 1) * 9 < l->donor_count + offset) {
                l->cursor += 9;
                if (l->cursor >= l->donor_count + offset) l->cursor = l->donor_count + offset - 1;
            }
            else if (accept && l->cursor >= 0 && l->cursor < l->donor_count + offset) {
                const char *blocked = iz_layered_donor_block(l, l->cursor);
                if (blocked) { layered_note(l, blocked); break; }
                l->donor_issue[0] = 0;
                l->settings.mode = l->cursor < offset ? l->cursor : IZ_DONOR_TITLE;
                l->settings.donor = l->settings.mode == IZ_DONOR_TITLE ? l->donors[l->cursor - offset] : 0;
                if (iz_layered_switch2_session(l))
                    l->settings.pinned_donor = l->settings.mode == IZ_DONOR_TITLE;
                layered_settings_changed(l);
                if (launch) {
                    if (l->data[0] && !iz_layered_settings_write(l->data, &l->settings))
                        layered_note(l, "Could not save the selected donor.");
                    else layered_request_start(b, self);
                } else {
                    layered_back(b);
                }
            }
            break;
        }
        case IZ_LFS_CHOOSE_ARCHIVE:
            if ((keys & grid_up) && l->cursor > 0) --l->cursor;
            else if ((keys & grid_down) && l->cursor + 1 < l->archive_count) ++l->cursor;
            else if (accept) layered_choose_archive(b, self, l->cursor);
            break;
        case IZ_LFS_EXTRACT:
            if (accept) layered_prepare(l, self);
            break;
        case IZ_LFS_ARCHIVE_RECOVERY:
            if (accept) {
                iz_layered_begin_unpack(l, self);
                if (l->screen == IZ_LFS_EXTRACTING) appletSetAutoSleepDisabled(true);
            }
            break;
        case IZ_LFS_CONFIRM_COPY:
            if (keys & grid_up) l->replace_previous = true;
            else if (keys & grid_down) l->replace_previous = false;
            else if (accept) layered_prepare(l, self);
            break;
        case IZ_LFS_CONFIRM_ROUTE:
            if (accept) {
                l->fallback_donor = 0;
                l->preview_ready = false;
                start_layered_work(b, self, LAYERED_PREVIEW);
            } else if ((keys & HidNpadButton_X) && l->preview_ready && l->preview.donor) {
                l->fallback_donor = l->preview.donor;
                layered_request_start(b, self);
            }
            break;
        case IZ_LFS_CONFIRM_SAVE:
            if (accept) confirm_donor_resize(b, self);
            break;
        case IZ_LFS_CONFIRM_BITS:
        case IZ_LFS_CONFIRM_SERVICES:
            if (accept) {
                if (l->screen == IZ_LFS_CONFIRM_BITS) l->bits_ok = true;
                else l->services_ok = true;
                layered_request_start(b, self);
            }
            break;
        default:
            return false;
    }
    return true;
}
