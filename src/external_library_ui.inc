// SPDX-License-Identifier: GPL-2.0-or-later
#include "external_library_jobs.inc"
#include "launch_readiness.h"

static void external_error(ExternalLibrary *ext, const char *action, int error) {
    const char *why;
    switch (error) {
        case ENODEV: why = ext->kind == IZ_EXTERNAL_USB ? "Check that a USB drive is connected." : strerror(error); break;
        case EHOSTUNREACH: case ENETUNREACH: case ETIMEDOUT: case ECONNREFUSED:
            why = ext->kind == IZ_EXTERNAL_PC ? "Check PC Link on your computer. Press B, then Y to set the PC address." : strerror(error); break;
        case ENOTRECOVERABLE: why = ext->kind == IZ_EXTERNAL_USB ? IZ_EXTERNAL_USB_RESTART : strerror(error); break;
        case ENOSPC: why = "The SD card needs more free space."; break;
        case ENOTSUP: why = ext->kind == IZ_EXTERNAL_USB ?
            "Check USB support, the FAT32 or exFAT drive and the prepared game folder." :
            "Check the prepared game folder. Some layouts require the SD card library."; break;
        default: why = strerror(error); break;
    }
    snprintf(ext->message, sizeof ext->message, "%s: %s (%d)", action, why, error);
}

static const char *external_name(const IzExternalGame *game) {
    const char *slash = strrchr(game->folder, '/');
    return slash && slash[1] ? slash + 1 : game->folder;
}

static bool external_slow(const IzExternalSpeed *speed, int game_kind) {
    // Upstream's thresholds use decimal MB/s; the read sample reports binary MiB/s.
    const double threshold = game_kind == 2 || game_kind == 3 ? 25.0 : 10.0;
    return speed->measured && speed->mib_per_sec * 1.048576 < threshold;
}

static void external_speed_text(const ExternalLibraryJob *job, char *out, size_t room) {
    const char *link = job->kind == IZ_EXTERNAL_USB ? "USB" : job->speed.link == IZ_EXT_LINK_WIFI ? "Wi-Fi" :
        job->speed.link == IZ_EXT_LINK_WIRED ? "Wired network" : "Network connection type unknown";
    if (job->speed.measured) snprintf(out, room, "%s  ·  %.1f MiB/s", link, job->speed.mib_per_sec);
    else snprintf(out, room, "%s  ·  Read speed unavailable", link);
}

static void open_external_prepared(Browser *b, const char *self, ExternalLibraryJob *job, bool confirmed) {
    int rc = iz_layered_external_begin(&b->layered, self, &job->chosen, job->local_folder,
                                       job->kind, job->endpoint, job->observed);
    if (rc) {
        if (rc == EACCES)
            strcpy(b->external.message, "The active host confirmation expired. Select the game again.");
        else external_error(&b->external, "Open game", rc);
        return;
    }
    b->layered_parent = DIALOG_EXTERNAL_GAMES;
    b->layered_options.active = false;
    b->layered_options.refresh_donors = false;
    b->layered_entry = (Entry){.title_id = job->chosen.title, .bytes = job->chosen.image_bytes,
        .layered_only = true, .switch1 = b->layered.metadata.kind == 1 || b->layered.metadata.kind == 4,
        .switch2_edition = b->layered.metadata.kind == 3};
    if (b->layered_entry.switch2_edition && b->host_platform == IZ_HOST_SWITCH1) {
        show_switch2_host_required(b, b->layered.name);
        return;
    }
    external_speed_text(job, b->external.message, sizeof b->external.message);
    const bool wifi = job->kind == IZ_EXTERNAL_PC && job->speed.link == IZ_EXT_LINK_WIFI;
    if (!confirmed && (wifi || external_slow(&job->speed, b->layered.metadata.kind))) {
        b->external.review = job;
        return;
    }
    snprintf(b->layered_entry.title, sizeof b->layered_entry.title, "%s", b->layered.name);
    if (b->layered_entry.switch1 && b->layered.support.usable && b->host_platform == IZ_HOST_SWITCH1)
        b->layered.host_candidate = b->host_program_id;
    b->dialog = DIALOG_LAYERED;
    layered_request_start(b, self);
}

static void open_external_options(Browser *b, const char *self, const ExternalLibraryJob *job) {
    int rc = iz_layered_external_options_begin(&b->layered, self, &job->chosen, &job->options);
    if (rc) {
        external_error(&b->external, "Open options", rc);
        return;
    }
    b->layered_entry = (Entry){.title_id = job->chosen.title, .bytes = job->chosen.image_bytes,
        .layered_only = true, .switch1 = job->options.kind == 1 || job->options.kind == 4,
        .switch2_edition = job->options.kind == 3};
    snprintf(b->layered_entry.title, sizeof b->layered_entry.title, "%s", b->layered.name);
    b->layered_options.active = b->layered_options.refresh_donors = false;
    b->layered_parent = DIALOG_EXTERNAL_GAMES;
    b->external.message[0] = 0;
    b->dialog = DIALOG_LAYERED;
}

static void external_scan_failed(ExternalLibrary *ext) {
    strcpy(ext->last_scan[ext->kind], "Last scan failed  ·  Select to retry");
}

static void external_begin_scan(Browser *b) {
    ExternalLibrary *ext = &b->external;
    ext->rescan = false;
    int rc = external_start_job(ext, NULL, (IzPathHost){0}, false, false);
    if (rc) {
        if (!ext->file_path[0]) external_scan_failed(ext);
        external_error(ext, "Start scan", rc);
    } else strcpy(ext->message, ext->file_path[0] ? "Reading folder…" :
                ext->kind == IZ_EXTERNAL_USB ? "Looking for USB games and archives…" : "Connecting to PC Link and checking games…");
}

static bool external_protocol14(Browser *b, const IzExternalGame *game) {
    ExternalLibrary *ext=&b->external;
    LfsSupport host;
    lfs_support(&host);
    br_accept_host(&b->layered.support,&b->layered.paths_grant,host);
    b->session_paths=b->layered.support.confirmed_paths;
    if (host.answered && host.protocol == 14) {
        if (host.usable && host.ready_host_pid) return true;
        strcpy(ext->message,"External LayeredFS unavailable. Check kaiHEN or use microSD.");
        return false;
    }
    snprintf(ext->message, sizeof ext->message, "External LayeredFS needs protocol 14. %s",
             br_external_prepared(game) ? "Press A for Direct with 64-bit games." :
             "Open the NUP directly or install on microSD.");
    return false;
}

static const char *external_folder_action(const IzExternalGame *game, bool pc) {
    if (br_external_prepared(game))
        return pc ? "A  Direct  ·  ZL  LayeredFS" : "A  Direct  ·  ZL  Install on SD";
    if (!pc && game->title >> 56 == 1 && (game->kind == 1 || game->kind == 4)) return "A  Install on SD";
    return "A  LayeredFS";
}

static void external_clear_list(ExternalLibrary *ext) {
    usb_free_directory(&ext->files);
    usb_free_directory(&ext->archives);
    ext->has_usb_game = false;
    ext->file_selected = 0;
    ext->prep_confirmation[0] = 0;
    ext->delete_confirmation = false;
    free(ext->items);
    ext->items = NULL;
    ext->count = ext->selected = ext->invalid = 0;
    ext->resolved[0] = 0;
}

static void external_usb_removed(ExternalLibrary *ext) {
    external_remember(ext);
    external_clear_list(ext);
    // A replacement drive may not have the same folders. Manual refresh
    // must work even when no further USB state event reaches the browser.
    if (ext->file_path[0]) strcpy(ext->file_path, "/");
    ext->file_focus[0] = 0;
    ext->last_scan[IZ_EXTERNAL_USB][0] = 0;
    ext->usb_disconnected = true;
    ext->usb_volume[0] = 0;
    strcpy(ext->message, "USB drive disconnected.");
}

static void external_open_list(Browser *b, IzExternalKind kind, const char *path, const UsbFileRow *focus) {
    ExternalLibrary *ext = &b->external;
    external_remember(ext);
    external_cancel(ext);
    snprintf(ext->file_focus, sizeof ext->file_focus, "%s", focus ? focus->name : "");
    ext->file_focus_bytes = focus ? focus->bytes : 0;
    ext->file_focus_directory = focus && focus->directory;
    if (path != ext->file_path)
        snprintf(ext->file_path, sizeof ext->file_path, "%s", path ? path : "");
    external_clear_list(ext);
    ext->kind = kind;
    b->dialog = DIALOG_EXTERNAL_GAMES;
    if (ext->job) {
        ext->rescan = true;
        strcpy(ext->message, "Closing the previous connection…");
    } else external_begin_scan(b);
}

static void external_select_source(Browser *b, IzExternalKind kind) {
    external_open_list(b, kind, NULL, NULL);
}

static bool poll_external_library(Browser *b, const char *self) {
    ExternalLibrary *ext = &b->external;
    if (!ext->job && !ext->review && b->dialog == DIALOG_EXTERNAL_GAMES && ext->kind == IZ_EXTERNAL_USB) {
        if (!ext->watch_attempted || (ext->watching && armGetSystemTick() >= ext->next_watch)) {
            const int changed = iz_usb_watch_drive(!ext->watch_attempted);
            ext->watch_attempted = true;
            ext->watching = changed >= 0;
            ext->next_watch = armGetSystemTick() + armNsToTicks(500000000);
            if (changed == 2) {
                external_usb_removed(ext);
                return true;
            }
            if (changed == 1) {
                external_open_list(b, IZ_EXTERNAL_USB, ext->file_path[0] ? "/" : NULL, NULL);
                return true;
            }
        }
        return false;
    }
    if (ext->watch_attempted) external_stop_watch(ext);
    if (!ext->job) return false;
    if (!atomic_load_explicit(&ext->job->finished, memory_order_acquire)) return ext->job->copy_name[0];
    ExternalLibraryJob *job = external_join(ext);
    if (job->kind == IZ_EXTERNAL_USB && ext->kind == IZ_EXTERNAL_USB && !external_cancelled(job)) {
        if (job->usb_volume[0]) strcpy(ext->usb_volume, job->usb_volume);
        else if (job->result && !job->preparing && !job->options_only && !job->copy_name[0])
            ext->usb_volume[0] = 0;
    }
    if (job->file_action == USB_FILE_REMOVE_UNFINISHED) {
        if (job->result == ECANCELED) strcpy(ext->message, "Removal cancelled. You can retry.");
        else if (job->result) external_error(ext, "Remove unfinished folder", job->result);
        else {
            UsbDirectory *dir = &ext->files;
            const size_t selected = ext->file_selected;
            if (selected < dir->count && !strcmp(dir->rows[selected].name, job->copy_name)) {
                free(dir->rows[selected].name);
                memmove(dir->rows + selected, dir->rows + selected + 1, (dir->count - selected - 1) * sizeof *dir->rows);
                --dir->count;
                if (selected && selected == dir->count) --ext->file_selected;
            }
            strcpy(ext->message, "Unfinished folder removed. Select the archive to prepare it again.");
            ext->prep_confirmation[0] = 0;
        }
        external_dispose_job(job);
        return true;
    }
    if (job->file_action == USB_FILE_IMPORT_MOD) {
        ext->mod_changed |= job->mod_saved;
        if (!job->result) snprintf(ext->mod_focus, sizeof ext->mod_focus, "%.95s", job->copy_name);
        if (job->result == ECANCELED)
            strcpy(ext->message, job->mod_saved ? "Import cancelled. The copy is in Mod archives." : "Import cancelled.");
        else if (job->mod_message[0]) strcpy(ext->message, job->mod_message);
        else if (job->result == EEXIST) strcpy(ext->message, "A different archive has this name on microSD. Rename the USB archive or check Mod archives.");
        else if (job->result == EBADMSG) strcpy(ext->message, "This file is not a readable ZIP or 7z mod archive.");
        else external_error(ext, "Import mod", job->result);
        external_dispose_job(job);
        return true;
    }
    if (usb_install_to_sd(job->file_action)) {
        const IzLayeredProgress *prep = &job->prep_result;
        strcpy(ext->prep_confirmation, prep->recovery);
        if (!job->result && job->local_folder[0]) {
            strcpy(ext->installed_game, job->local_folder);
            strcpy(ext->message, "RomFS ready on microSD.");
        } else if (job->result == ENOTRECOVERABLE) external_error(ext, "Import to microSD", job->result);
        else if (prep->recovery[0]) strcpy(ext->message, "An unfinished preparation exists. Press A again to keep it and retry.");
        else if (prep->error[0]) snprintf(ext->message, sizeof ext->message, "%.255s", prep->error);
        else if (job->result == ECANCELED) strcpy(ext->message, "Preparation cancelled.");
        else external_error(ext, "Import to microSD", job->result ? job->result : EIO);
        external_dispose_job(job);
        return true;
    }
    if (job->file_action == USB_FILE_PLAY_NUP) {
        if (external_cancelled(job)) strcpy(ext->message, "Launch cancelled.");
        else if (job->result == EBADMSG) strcpy(ext->message, "Could not read the NUP. Check the game and all of its parts.");
        else if (job->result) external_error(ext, "Open external game", job->result);
        else queue_direct_with_account(b, self, job->local_folder, job->chosen.title, NULL, job->startup_account);
        external_dispose_job(job);
        return true;
    }
    if (job->copy_name[0]) {
        if (job->result == ECANCELED) strcpy(ext->message, "Copy cancelled.");
        else if (job->result == EBADMSG) strcpy(ext->message, "The game archive is damaged or missing parts.");
        else if (job->result == EEXIST) strcpy(ext->message, "The destination already exists on the SD card.");
        else if (job->result) external_error(ext, "Copy to SD", job->result);
        else {
            ext->sd_changed = true;
            snprintf(ext->message, sizeof ext->message, "Copied to %.225s", job->local_folder);
        }
        external_dispose_job(job);
        return true;
    }
    if (!external_cancelled(job) && b->dialog == DIALOG_EXTERNAL_GAMES && job->kind == ext->kind) {
        const bool host_changed = job->preparing && !job->checked_host && job->result == ESTALE;
        if (job->preparing && !job->grant_confirmed && b->layered.paths_grant.pid &&
            (host_changed || (job->observed.pid && !iz_path_same_host(job->observed, b->layered.paths_grant)))) {
            b->layered.paths_grant = (IzPathHost){0};
            b->layered.support.confirmed_paths = b->session_paths = false;
        }
        if (job->kind == IZ_EXTERNAL_USB && !job->preparing && !job->options_only && job->result == ENODEV) {
            external_usb_removed(ext);
        } else if (job->result) {
            if (!job->file_path[0] && !job->preparing && !job->options_only)
                external_scan_failed(ext);
            if (job->preparing && !job->checked_host && job->result == ENOTSUP) {
                if (job->iz2s_fast7_on_sd)
                    strcpy(ext->message, ext->kind == IZ_EXTERNAL_USB ?
                        "IZ2S fast7 loads LayeredFS games from microSD. Select the original archive and press Y to copy it to SD." :
                        "IZ2S fast7 loads LayeredFS games from microSD. Transfer the game to the SD card library first.");
                else strcpy(ext->message, "This source requires a supported kaiHEN HEN/RO pair on SD and an active protocol 14 host.");
            } else if (host_changed)
                strcpy(ext->message, "The active host changed. Select the game again.");
            else if (job->checked_host && job->result == ESTALE)
                strcpy(ext->message, "The game files changed during preparation. Refresh the list and select the game again.");
            else external_error(ext, job->file_path[0] ? "Read folder" : job->options_only ? "Open options" : job->preparing ? "Prepare game" : "Scan", job->result);
        } else if (job->file_path[0]) {
            ext->usb_disconnected = false;
            ext->files = job->files;
            job->files = (UsbDirectory){0};
            ext->has_usb_game = job->has_usb_romfs && job->has_usb_exefs;
            ext->message[0] = 0;
            if (!ext->files.count) strcpy(ext->message, "No matching files.");
            for (size_t i = 0; ext->file_focus[0] && i < ext->files.count; ++i) {
                const UsbFileRow *row = &ext->files.rows[i];
                if (ext->file_focus_directory == row->directory && ext->file_focus_bytes == row->bytes &&
                    !strcmp(ext->file_focus, row->name)) {
                    ext->file_selected = i;
                    break;
                }
            }
        } else if (job->options_only) {
            open_external_options(b, self, job);
        } else if (job->needs_grant) {
            ext->review = job;
        } else if (job->preparing) {
            ext->message[0] = 0;
            open_external_prepared(b, self, job, false);
        } else {
            external_adopt(ext, job);
            if (job->kind == IZ_EXTERNAL_USB) ext->usb_disconnected = false;
            const size_t total = external_total(ext);
            snprintf(ext->last_scan[ext->kind], sizeof ext->last_scan[0], "Last scan  ·  %zu %s%s%s",
                     total, total == 1 ? "item" : "items", ext->resolved[0] ? "  ·  " : "", ext->resolved);
            if (ext->invalid)
                snprintf(ext->message, sizeof ext->message, "%u incomplete or unsupported game folders", ext->invalid);
            else if (!external_total(ext))
                strcpy(ext->message, "No games or archives found.");
            else ext->message[0] = 0;
        }
    }
    if (ext->review != job) external_dispose_job(job);
    if (ext->rescan && b->dialog == DIALOG_EXTERNAL_GAMES) external_begin_scan(b);
    return true;
}

static void external_pc_address(Browser *b) {
    ExternalLibrary *ext=&b->external;
    SwkbdConfig keyboard;
    if (R_FAILED(swkbdCreate(&keyboard, 0))) {
        strcpy(ext->message, "Could not open the address keyboard.");
        return;
    }
    char input[22] = {0};
    swkbdConfigMakePresetDefault(&keyboard);
    swkbdConfigSetHeaderText(&keyboard, "PC Link address");
    swkbdConfigSetGuideText(&keyboard, "IPv4 address and port, or empty for automatic discovery");
    swkbdConfigSetInitialText(&keyboard, ext->pc_address);
    swkbdConfigSetStringLenMax(&keyboard, sizeof input - 1);
    Result rc = swkbdShow(&keyboard, input, sizeof input);
    swkbdClose(&keyboard);
    if (R_SUCCEEDED(rc)) {
        char address[IZ_PC_HOST_CAP]={0};
        if (*input && iz_pc_endpoint(input,address)) {
            strcpy(ext->message,"Enter a local IPv4 address, optionally with a port. Clear it for auto discovery.");
            return;
        }
        if (strcmp(ext->pc_address,address)) {
            ext->last_scan[IZ_EXTERNAL_PC][0]=0;
            ext->resolved[0]=0;
        }
        strcpy(ext->pc_address,address);
        if (!remember_pc_link(b,address))
            strcpy(ext->message,"Could not save PC Link settings. This change lasts until exit.");
        else strcpy(ext->message,*address ? "PC address saved." : "Automatic discovery enabled.");
    }
}

static void draw_usb_files(const ExternalLibrary *ext) {
    draw_background(true);
    char path[IZ_EXT_PATH + 5], count[50];
    snprintf(path, sizeof path, "USB:%s", ext->file_path);
    snprintf(count, sizeof count, ext->job ? "Reading folder…" : "%zu entries", ext->files.count);
    text(89, 64, ext->mod_picker ? "IMPORT MOD FROM USB" : "USB FILES", TEAL, BG, BODY_TEXT, 610);
    const char *status = ext->job ? "Reading…" : ext->usb_disconnected ? "Disconnected" : ext->usb_volume;
    if (*status) text(720, 64, status, MUTED, BG, BODY_TEXT, 1100);
    text(88, 166, path, TEXT, PANEL, BODY_TEXT, 875);
    text(1010, 166, count, MUTED, PANEL, FOOTER_TEXT, 190);
    draw_file_columns();
    const size_t first = ext->file_selected / FILE_PAGE * FILE_PAGE;
    for (size_t i = first; i < ext->files.count && i - first < FILE_PAGE; ++i) {
        const UsbFileRow *row = &ext->files.rows[i];
        const char *type = row->directory ? "Folder" : ext->mod_picker ? "Mod archive" : iz_usb_nup_candidate(row->name) ? "NUP" :
            iz_usb_dump_candidate(row->name) ? "Game archive" : !strcmp(row->name, "romfs.bin") ? "RomFS" : "File";
        draw_file_row(i - first, row->name, type, row->bytes, row->directory, ext->file_selected == i, MUTED, MUTED);
    }
    if (ext->files.count) {
        char position[64];
        snprintf(position, sizeof position, "%zu / %zu", first / FILE_PAGE + 1,
                 (ext->files.count + FILE_PAGE - 1) / FILE_PAGE);
        text(1112, 884, position, MUTED, PANEL, FOOTER_TEXT, 85);
        const UsbFileRow *row = &ext->files.rows[ext->file_selected];
        wrapped_title(1290, 213, row->name, TITLE_TEXT, 530);
    }
    if (ext->mod_picker) {
        text(1290, 342, "Install for this game", TEAL, PANEL, BODY_TEXT, 530);
        wrapped_title(1290, 396, ext->mod_game, BODY_TEXT, 530);
        wrapped_title(1290, 490, "Choose a ZIP or 7z archive. Installed mods can be enabled in Mods.", BODY_TEXT, 530);
    } else text(1290, 342, ext->show_all_files ? "All files" : "Game files", TEAL, PANEL, BODY_TEXT, 530);
    if (!ext->mod_picker && ext->has_usb_game)
        wrapped_title(1290, 439, "This folder contains ExeFS and RomFS. Press ZR to install it on microSD.",
                      BODY_TEXT, 530);
    if (ext->message[0]) wrapped_title(1290, 705, ext->message, BODY_TEXT, 530);
}

static void draw_external_library(const Browser *b) {
    const ExternalLibrary *ext = &b->external;
    if (b->dialog == DIALOG_EXTERNAL_GAMES && ext->delete_confirmation && ext->files.count) {
        const UsbFileRow *row = &ext->files.rows[ext->file_selected];
        game_menu_page("Remove unfinished preparation?", row->name, MENU_ICON_FOLDER_OPEN);
        wrapped_title(GAME_MENU_X, GAME_MENU_BODY_Y,
                      "This will delete the selected temporary folder from the USB drive.",
                      BODY_TEXT, GAME_MENU_WIDTH);
        return;
    }
    if (b->dialog == DIALOG_EXTERNAL_GAMES && ext->job && ext->job->copy_name[0]) {
        const ExternalLibraryJob *job = ext->job;
        if (job->file_action == USB_FILE_REMOVE_UNFINISHED) {
            game_menu_page("Removing unfinished folder", job->copy_name, MENU_ICON_FOLDER_OPEN);
            const char *status = atomic_load(&job->cancelled) ? "Cancelling…" : "Removing files…";
            text(GAME_MENU_X, GAME_MENU_BODY_Y, status, TEAL, PANEL, BODY_TEXT, GAME_MENU_WIDTH);
            return;
        }
        const bool play = job->file_action == USB_FILE_PLAY_NUP;
        const bool prep = usb_install_to_sd(job->file_action);
        const UsbPreparePhase phase = atomic_load(&job->prepare_phase);
        const bool mod = job->file_action == USB_FILE_IMPORT_MOD;
        game_menu_page(mod ? "Import mod from USB" : play ? "Open external game" :
                       prep ? "Install RomFS on microSD" : "Copy to SD card",
                       job->copy_name, MENU_ICON_HARD_DRIVE);
        const uint64_t total = atomic_load(&job->copy_total), copied = atomic_load(&job->copied);
        char progress[112];
        if (atomic_load(&job->cancelled)) strcpy(progress, "Cancelling…");
        else if (mod && atomic_load(&job->mod_installing)) strcpy(progress, "Checking and installing the mod…");
        else if (play) strcpy(progress, "Reading the game index…");
        else if (prep) {
            static const char *const phases[] = {
                [USB_PREPARE_EXISTING] = "Looking for a prepared copy…",
                [USB_PREPARE_ARCHIVE] = "Checking the game archive…",
                [USB_PREPARE_SPACE] = IZ_USB_STAGE_SPACE,
                [USB_PREPARE_READ] = IZ_USB_STAGE_READ,
                [USB_PREPARE_UNPACK] = IZ_USB_STAGE_UNPACK,
                [USB_PREPARE_WRITE] = IZ_USB_STAGE_WRITE,
                [USB_PREPARE_FLUSH] = IZ_USB_STAGE_FLUSH,
                [USB_PREPARE_VERIFY] = IZ_USB_STAGE_VERIFY,
                [USB_PREPARE_COMMIT] = IZ_USB_STAGE_COMMIT,
                [USB_PREPARE_SD_SPACE] = IZ_USB_STAGE_SD_SPACE,
                [USB_PREPARE_SD_EXEFS] = IZ_USB_STAGE_SD_EXEFS,
                [USB_PREPARE_SD_WRITE] = IZ_USB_STAGE_SD_WRITE,
                [USB_PREPARE_SD_FLUSH] = IZ_USB_STAGE_SD_FLUSH,
                [USB_PREPARE_SD_VERIFY] = IZ_USB_STAGE_SD_VERIFY,
            };
            snprintf(progress, sizeof progress, "%s", phases[phase]);
            const uint64_t last = atomic_load(&job->prepare_activity_tick), now = armGetSystemTick();
            const uint64_t stalled = now >= last ? (now - last) / armNsToTicks(1000000000) : 0;
            if (stalled >= 3) {
                char waiting[80];
                snprintf(waiting, sizeof waiting, "No new progress for %llu s", (unsigned long long)stalled);
                text(GAME_MENU_X, GAME_MENU_BODY_Y + 2 * GAME_MENU_ROW_STEP, waiting, MUTED, PANEL, BODY_TEXT,
                     GAME_MENU_WIDTH);
            }
            if (total && phase != USB_PREPARE_SPACE && phase != USB_PREPARE_SD_SPACE) {
                char detail[112];
                const uint64_t rate = atomic_load(&job->prepare_bytes_per_second);
                int length = snprintf(detail, sizeof detail, "%.1f / %.1f MiB prepared", copied / 1048576.0,
                                      total / 1048576.0);
                if (stalled < 3 && rate && (phase == USB_PREPARE_READ || phase == USB_PREPARE_WRITE ||
                    phase == USB_PREPARE_UNPACK || phase == USB_PREPARE_SD_EXEFS || phase == USB_PREPARE_SD_WRITE) &&
                    length > 0 && (size_t)length < sizeof detail)
                    snprintf(detail + length, sizeof detail - (size_t)length, "  ·  %.1f MiB/s", rate / 1048576.0);
                text(GAME_MENU_X, GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP, detail, TEXT, PANEL, BODY_TEXT,
                     GAME_MENU_WIDTH);
            }
        } else if (!total) strcpy(progress, "Checking the archive…");
        else snprintf(progress, sizeof progress, "%.1f / %.1f MiB copied%s", copied / 1048576.0, total / 1048576.0,
                      copied >= total ? "  ·  Finishing" : "");
        text(GAME_MENU_X, GAME_MENU_BODY_Y, progress, TEAL, PANEL, BODY_TEXT, GAME_MENU_WIDTH);
        return;
    }
    if (b->dialog == DIALOG_EXTERNAL_GAMES && ext->review) {
        const ExternalLibraryJob *job = ext->review;
        if (job->needs_grant) {
            char host[100];
            snprintf(host, sizeof host, "Active host PID %llu  ·  Protocol %d", (unsigned long long)job->observed.pid,
                     job->observed.protocol);
            game_menu_page("Allow external game files?", external_name(&job->chosen), MENU_ICON_FOLDER_OPEN);
            text(GAME_MENU_X, GAME_MENU_BODY_Y, host, TEAL, PANEL, BODY_TEXT, GAME_MENU_WIDTH);
            wrapped_title(GAME_MENU_X, GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP,
                          "The files on SD match a supported kaiHEN build. Continue if this console is running that build.",
                          BODY_TEXT, GAME_MENU_WIDTH);
            wrapped_title(GAME_MENU_X, GAME_MENU_BODY_Y + 3 * GAME_MENU_ROW_STEP,
                          "For a session-wide confirmation, open External RomFS paths in Global settings.",
                          BODY_TEXT, GAME_MENU_WIDTH);
            return;
        }
        char summary[112];
        external_speed_text(job, summary, sizeof summary);
        game_menu_page("External read performance", b->layered.name, MENU_ICON_HARD_DRIVE);
        text(GAME_MENU_X, GAME_MENU_BODY_Y, summary, TEAL, PANEL, BODY_TEXT, GAME_MENU_WIDTH);
        int y = GAME_MENU_BODY_Y + GAME_MENU_ROW_STEP;
        if (external_slow(&job->speed, b->layered.metadata.kind)) {
            const bool native = b->layered.metadata.kind == 2 || b->layered.metadata.kind == 3;
            wrapped_title(GAME_MENU_X, y, native ? "This game may pause while loading below 25 MB/s." :
                "This game may pause while loading below 10 MB/s.", BODY_TEXT, GAME_MENU_WIDTH);
            y += 2 * GAME_MENU_ROW_STEP;
        }
        if (job->kind == IZ_EXTERNAL_PC && job->speed.link == IZ_EXT_LINK_WIFI)
            wrapped_title(GAME_MENU_X, y, "Wi-Fi read speeds can change during play. A wired connection is more consistent.",
                          BODY_TEXT, GAME_MENU_WIDTH);
        return;
    }
    if (b->dialog == DIALOG_EXTERNAL_SOURCES) {
        game_menu_page("Library sources", "Choose where to browse games", MENU_ICON_FOLDER_OPEN);
        const char *labels[] = {"SD card library", "USB drive", "PC Link",
                                "Browse SD card files", "Browse USB files"};
        const char *details[] = {"Games on this console",
            ext->last_scan[IZ_EXTERNAL_USB][0] ? ext->last_scan[IZ_EXTERNAL_USB] :
                ext->usb_disconnected ? "Disconnected  ·  Select to reconnect" : "NUP, NSP, XCI, NSZ and prepared games",
            ext->last_scan[IZ_EXTERNAL_PC][0] ? ext->last_scan[IZ_EXTERNAL_PC] :
                ext->pc_address[0] ? ext->pc_address : "Find a computer on the local network",
            "Open the SD card file browser",
            "Open folders and view files on the USB drive"};
        const IzMenuIcon icons[] = {MENU_ICON_GAMEPAD_2, MENU_ICON_HARD_DRIVE, MENU_ICON_MONITOR, MENU_ICON_FOLDER_OPEN, MENU_ICON_FOLDER_OPEN};
        for (unsigned i = 0; i < LIBRARY_SOURCE_COUNT; i++) {
            const int y = GAME_MENU_BODY_Y + i * GAME_MENU_ROW_STEP;
            if (i == LIBRARY_SOURCE_USB || i == LIBRARY_SOURCE_PC)
                experimental_row(y,labels[i],details[i],ext->source_row == i,icons[i]);
            else game_menu_icon_row(y,labels[i],details[i],ext->source_row == i,false,icons[i]);
        }
        if (ext->source_row == LIBRARY_SOURCE_USB || ext->source_row == LIBRARY_SOURCE_PC) {
            const int y = GAME_MENU_BODY_Y + LIBRARY_SOURCE_COUNT * GAME_MENU_ROW_STEP + 8;
            text(GAME_MENU_X, y, "Only external LayeredFS needs protocol 14.", TEAL, PANEL, BODY_TEXT, GAME_MENU_WIDTH);
            wrapped_title(GAME_MENU_X, y + 42, ext->source_row == LIBRARY_SOURCE_USB
                ? "Keep the USB drive connected until the game closes."
                : "Keep PC Link open on the computer during play.", BODY_TEXT, GAME_MENU_WIDTH);
            wrapped_title(GAME_MENU_X, y + 84,
                "A disconnect may freeze the game. Unsaved progress can be lost.",
                BODY_TEXT, GAME_MENU_WIDTH);
            wrapped_title(GAME_MENU_X, y + 160,
                "If needed, close from HOME. Reopen BreRun to restore the donor.",
                BODY_TEXT, GAME_MENU_WIDTH);
        }
    } else if (ext->file_path[0]) {
        draw_usb_files(ext);
        return;
    } else {
        const bool pc = ext->kind == IZ_EXTERNAL_PC;
        char subtitle[128];
        if (pc && ext->resolved[0]) snprintf(subtitle, sizeof subtitle, "PC Link  ·  %s", ext->resolved);
        else if (pc) strcpy(subtitle, "PC Link");
        else if (ext->job) strcpy(subtitle, "USB drive  ·  Reading…");
        else if (ext->usb_disconnected) strcpy(subtitle, "USB drive  ·  Disconnected");
        else if (ext->usb_volume[0]) snprintf(subtitle, sizeof subtitle, "USB · %s", ext->usb_volume);
        else strcpy(subtitle, "USB drive");
        game_menu_page("External games", subtitle, pc ? MENU_ICON_MONITOR : MENU_ICON_HARD_DRIVE);
        const size_t count = external_total(ext);
        if (!count) {
            wrapped_title(GAME_MENU_X, GAME_MENU_BODY_Y, ext->message, BODY_TEXT, GAME_MENU_WIDTH);
            if (!ext->job) {
                const int y = GAME_MENU_BODY_Y + 2 * GAME_MENU_ROW_STEP;
                text(GAME_MENU_X, y, "Use NUP, NSP, XCI or a prepared folder", TEAL, PANEL, BODY_TEXT, GAME_MENU_WIDTH);
                text(GAME_MENU_X, y + GAME_MENU_ROW_STEP, "exefs/main", TEXT, PANEL, BODY_TEXT, GAME_MENU_WIDTH);
                text(GAME_MENU_X, y + GAME_MENU_ROW_STEP + 40, "exefs/main.npdm", TEXT, PANEL, BODY_TEXT, GAME_MENU_WIDTH);
                text(GAME_MENU_X, y + GAME_MENU_ROW_STEP + 80, "romfs.bin", TEXT, PANEL, BODY_TEXT, GAME_MENU_WIDTH);
                if (!pc) wrapped_title(GAME_MENU_X, y + 3 * GAME_MENU_ROW_STEP,
                    "R opens the USB file browser to browse other folders.",
                    BODY_TEXT, GAME_MENU_WIDTH);
            }
            return;
        }
        enum { PAGE = 8 };
        size_t first = ext->selected / PAGE * PAGE;
        for (size_t i = first; i < count && i - first < PAGE; ++i) {
            char detail[100];
            const int y = GAME_MENU_BODY_Y + (int)(i - first) * GAME_MENU_ROW_STEP;
            if (i < ext->count) {
                const IzExternalGame *game = &ext->items[i];
                const bool lfs=!br_external_prepared(game) &&
                    (pc || game->title >> 56 != 1 || (game->kind != 1 && game->kind != 4));
                const char *issue=br_route_issue(&b->layered.support,b->recovery_retry,lfs,true);
                snprintf(detail, sizeof detail, "%s  ·  %llu MiB", issue ? issue : external_folder_action(game, pc),
                         (unsigned long long)(game->image_bytes / 1048576));
                game_menu_icon_row(y, external_name(game), detail, ext->selected == i, false, MENU_ICON_GAMEPAD_2);
            } else {
                const UsbFileRow *row = &ext->archives.rows[i - ext->count];
                const char *name = usb_archive_name(row);
                const char *action = br_external_image(name) ? (pc ? "A  Direct from PC" : "A  Direct  ·  ZL  Prepare on SD") :
                    iz_usb_nup_candidate(name) ? (pc ? "A  Direct from PC" : "A  Direct from USB") :
                    iz_usb_prepare_candidate(name) ? "Prepare RomFS on microSD" : "Copy to SD";
                snprintf(detail, sizeof detail, "%s  ·  %.1f MiB", action, row->bytes / 1048576.0);
                game_menu_icon_row(y, row->name + 1, detail, ext->selected == i, false, MENU_ICON_FILES);
            }
        }
        char position[96];
        if (ext->selected < ext->count)
            snprintf(position, sizeof position, "%zu / %zu  ·  %016llX", ext->selected + 1, count,
                     (unsigned long long)ext->items[ext->selected].title);
        else snprintf(position, sizeof position, "%zu / %zu", ext->selected + 1, count);
        text(GAME_MENU_X, GAME_MENU_CONTEXT_Y, position, TEAL, PANEL, BODY_TEXT, GAME_MENU_WIDTH);
        if (!ext->message[0] && ext->selected < count &&
            (ext->selected < ext->count ? br_external_prepared(&ext->items[ext->selected]) :
              br_external_image(usb_archive_name(&ext->archives.rows[ext->selected - ext->count]))))
            wrapped_title(GAME_MENU_X, 795, "Switch 1 Direct needs a 64-bit game and the console's compat modules.",
                          BODY_TEXT, GAME_MENU_WIDTH);
    }
    if (ext->message[0])
        wrapped_title(GAME_MENU_X, 795, ext->message, BODY_TEXT, GAME_MENU_WIDTH);
}

static void usb_file_action(Browser *b, const char *self, const char *folder,
                            const UsbFileRow *row, bool copy) {
    ExternalLibrary *ext = &b->external;
    UsbFileAction action = USB_FILE_COPY;
    if (!copy && iz_usb_nup_candidate(row->name)) action = USB_FILE_PLAY_NUP;
    else if (!copy && iz_usb_prepare_candidate(row->name)) action = USB_FILE_PREPARE_SWITCH;
    else if (!copy) {
        if (iz_usb_dump_candidate(row->name))
            snprintf(ext->message, sizeof ext->message, "Press %s to copy this game archive to the SD card library.",
                     ext->file_path[0] ? "ZR" : "Y");
        else strcpy(ext->message, "Select a game archive or its first part to copy it to the SD card library.");
        return;
    }
    if (action == USB_FILE_PLAY_NUP && b->host_platform == IZ_HOST_SWITCH1) {
        show_switch2_host_required(b, row->name);
        return;
    }
    const int result = external_start(ext, NULL, (IzPathHost){0}, false, false, row, folder, action, self);
    if (result) external_error(ext, usb_install_to_sd(action) ? "Import to microSD" :
                               action == USB_FILE_COPY ? "Copy to SD" : "Open external game", result);
}

static void external_install_usb(ExternalLibrary *ext, const IzExternalGame *game) {
    char label[256];
    snprintf(label, sizeof label, "%.255s", external_name(game));
    const UsbFileRow row = {.name = label};
    int rc = external_start(ext, game, (IzPathHost){0}, false, false, &row, NULL, USB_FILE_INSTALL_ROMFS, NULL);
    if (rc) external_error(ext, "Import to microSD", rc);
}

static bool update_external_library(Browser *b, Scan *scan, const char *self, u64 keys) {
    ExternalLibrary *ext = &b->external;
    if (ext->job && ext->job->copy_name[0]) {
        if (!(keys & HidNpadButton_B)) return false;
        atomic_store(&ext->job->cancelled, true);
        return true;
    }
    if (ext->delete_confirmation) {
        if (!(keys & (HidNpadButton_A | HidNpadButton_B))) return false;
        ext->delete_confirmation = false;
        if (!(keys & HidNpadButton_B) && ext->file_selected < ext->files.count) {
            const UsbFileRow *row = &ext->files.rows[ext->file_selected];
            if (row->directory && iz_usb_unfinished_name(ext->file_path, row->name)) {
                int result = external_start(ext, NULL, (IzPathHost){0}, false, false, row, NULL,
                                            USB_FILE_REMOVE_UNFINISHED, NULL);
                if (result) external_error(ext, "Remove unfinished folder", result);
            }
        }
        return true;
    }
    if (ext->review) {
        if (!(keys & (HidNpadButton_A | HidNpadButton_B))) return false;
        ExternalLibraryJob *job = ext->review;
        ext->review = NULL;
        if (!(keys & HidNpadButton_B)) {
            if (job->needs_grant) {
                int rc = external_start_job(ext, &job->chosen, job->observed, true, false);
                if (rc) external_error(ext, "Prepare game", rc);
                else strcpy(ext->message, "Checking the host and preparing game files…");
            } else open_external_prepared(b, self, job, true);
        } else ext->message[0] = 0;
        external_dispose_job(job);
        return true;
    }
    if (b->dialog == DIALOG_EXTERNAL_SOURCES) {
        if (keys & (HidNpadButton_A | HidNpadButton_B)) ext->message[0] = 0;
        if (keys & HidNpadButton_B) b->dialog = DIALOG_NONE;
        else if ((keys & grid_up) && ext->source_row) ext->source_row--;
        else if ((keys & grid_down) && ext->source_row + 1 < LIBRARY_SOURCE_COUNT) ext->source_row++;
        else if ((keys & HidNpadButton_Y) && ext->source_row == LIBRARY_SOURCE_PC) {
            external_pc_address(b);
        }
        else if (keys & HidNpadButton_A) {
            if (ext->source_row == LIBRARY_SOURCE_SD) {
                b->dialog = DIALOG_NONE;
                if (ext->sd_changed) {
                    ext->sd_changed = false;
                    switch_view(b, scan, VIEW_LIBRARY);
                }
            } else if (ext->source_row == LIBRARY_SOURCE_FILES) {
                b->dialog = DIALOG_NONE;
                switch_view(b, scan, VIEW_FILES);
            } else if (ext->source_row == LIBRARY_SOURCE_USB_FILES) {
                external_open_list(b, IZ_EXTERNAL_USB, "/", NULL);
            } else external_select_source(b, ext->source_row == LIBRARY_SOURCE_USB ? IZ_EXTERNAL_USB : IZ_EXTERNAL_PC);
        } else return false;
    } else if ((keys & HidNpadButton_B) && ext->file_path[0] && strcmp(ext->file_path, "/")) {
        char parent[IZ_EXT_PATH];
        strcpy(parent, ext->file_path);
        char *slash = strrchr(parent, '/');
        const UsbFileRow child = {.name = strrchr(ext->file_path, '/') + 1, .directory = true};
        if (slash == parent) parent[1] = 0;
        else *slash = 0;
        external_open_list(b, IZ_EXTERNAL_USB, parent, &child);
    } else if (keys & HidNpadButton_B) {
        external_remember(ext);
        external_cancel(ext);
        ext->message[0] = 0;
        usb_free_directory(&ext->files);
        ext->file_selected = 0;
        ext->file_path[0] = 0;
        ext->mod_return = ext->mod_picker;
        ext->mod_picker = false;
        b->dialog = ext->mod_return ? DIALOG_LAYERED : DIALOG_EXTERNAL_SOURCES;
    } else if (ext->file_path[0]) {
        const size_t count = ext->files.count;
        const UsbFileRow *row = count ? &ext->files.rows[ext->file_selected] : NULL;
        if ((keys & (HidNpadButton_X | (ext->mod_picker ? 0 : HidNpadButton_Y))) && !ext->job) {
            if (!ext->mod_picker && (keys & HidNpadButton_Y)) ext->show_all_files = !ext->show_all_files;
            external_open_list(b, IZ_EXTERNAL_USB, ext->file_path, row);
        } else if (count && (keys & (grid_up | grid_down | HidNpadButton_L | HidNpadButton_R))) {
            const size_t before = ext->file_selected;
            const size_t step = keys & (HidNpadButton_L | HidNpadButton_R) ? FILE_PAGE : 1;
            if (keys & (grid_up | HidNpadButton_L))
                ext->file_selected = before > step ? before - step : 0;
            else ext->file_selected = step < count - before ? before + step : count - 1;
            if (before != ext->file_selected) ext->message[0] = ext->prep_confirmation[0] = 0;
#ifdef IZ_DIRECT_ENGINE
        } else if ((keys == HidNpadButton_A || keys == HidNpadButton_ZL) && !ext->job && !ext->mod_picker &&
                   row && !row->directory && br_external_image(row->name)) {
            if (keys == HidNpadButton_A) br_external_direct(b, self, ext->file_path, row->name, row->bytes, 0);
            else usb_file_action(b, self, ext->file_path, row, false);
#endif
        } else if ((keys & HidNpadButton_ZR) && !ext->job && !ext->mod_picker) {
            if (ext->has_usb_game) {
                IzExternalGame folder = {0};
                strcpy(folder.folder, ext->file_path);
                external_install_usb(ext, &folder);
            } else if (row && row->directory && iz_usb_unfinished_name(ext->file_path, row->name)) {
                ext->delete_confirmation = true;
            } else if (row && !row->directory && iz_usb_dump_candidate(row->name)) {
                usb_file_action(b, self, ext->file_path, row, true);
            } else return false;
        } else if ((keys & HidNpadButton_A) && row) {
            if (!row->directory) {
                if (ext->mod_picker) {
                    const int rc = external_start(ext, NULL, (IzPathHost){0}, false, false, row,
                                                  ext->file_path, USB_FILE_IMPORT_MOD, NULL);
                    if (rc) external_error(ext, "Import mod", rc);
                } else usb_file_action(b, self, ext->file_path, row, false);
                return true;
            }
            char path[IZ_EXT_PATH];
            int len = snprintf(path, sizeof path, "%s/%s", strcmp(ext->file_path, "/") ? ext->file_path : "", row->name);
            if (len < 0 || (size_t)len >= sizeof path) external_error(ext, "Open folder", ENAMETOOLONG);
            else external_open_list(b, IZ_EXTERNAL_USB, path, NULL);
        } else return false;
    } else if ((keys & HidNpadButton_R) && ext->kind == IZ_EXTERNAL_USB) {
        external_open_list(b, IZ_EXTERNAL_USB, "/", NULL);
    } else if (keys & HidNpadButton_X) {
        external_select_source(b, ext->kind);
    } else if (!ext->job && external_total(ext)) {
        if ((keys & grid_up) && ext->selected) {
            --ext->selected;
            ext->message[0] = ext->prep_confirmation[0] = 0;
        } else if ((keys & grid_down) && ext->selected + 1 < external_total(ext)) {
            ++ext->selected;
            ext->message[0] = ext->prep_confirmation[0] = 0;
#ifdef IZ_DIRECT_ENGINE
        } else if (keys == HidNpadButton_A && ext->selected < ext->count && br_external_prepared(&ext->items[ext->selected])) {
            const IzExternalGame *game = &ext->items[ext->selected];
            br_external_direct(b, self, game->folder, NULL, game->image_bytes, game->title);
#endif
        } else if (ext->selected >= ext->count && (keys & (HidNpadButton_A | HidNpadButton_Y
#ifdef IZ_DIRECT_ENGINE
            | HidNpadButton_ZL
#endif
        ))) {
            UsbFileRow row = ext->archives.rows[ext->selected - ext->count];
            const char *name = usb_archive_name(&row);
            char folder[IZ_EXT_PATH];
            const size_t prefix = name - row.name - 1;
            snprintf(folder, sizeof folder, "%.*s", (int)prefix, row.name);
            row.name += prefix + 1;
#ifdef IZ_DIRECT_ENGINE
            if (br_external_image(name) && keys == HidNpadButton_A) {
                br_external_direct(b, self, prefix ? folder : "/", name, row.bytes, 0);
                return true;
            }
            if (keys == HidNpadButton_ZL && ext->kind == IZ_EXTERNAL_USB && br_external_image(name)) {
                usb_file_action(b,self,prefix ? folder : "/",&row,false);
                return true;
            }
            if (keys & HidNpadButton_ZL) return false;
#endif
            usb_file_action(b, self, prefix ? folder : "/", &row, !(keys & HidNpadButton_A));
        } else if (keys & HidNpadButton_Y) {
            int rc = external_start_job(ext, &ext->items[ext->selected], (IzPathHost){0}, false, true);
            if (rc) external_error(ext, "Open options", rc);
            else strcpy(ext->message, "Reading game settings…");
        } else if ((keys & HidNpadButton_A) || (keys == HidNpadButton_ZL &&
                   ext->selected < ext->count && br_external_prepared(&ext->items[ext->selected]))) {
            const IzExternalGame *game = &ext->items[ext->selected];
            if (ext->kind == IZ_EXTERNAL_USB && game->title >> 56 == 1 && (game->kind == 1 || game->kind == 4)) {
                external_install_usb(ext, game);
            } else if (b->host_platform == IZ_HOST_SWITCH1 && iz_program_platform(game->title) == IZ_HOST_SWITCH2) {
                show_switch2_host_required(b, external_name(game));
            } else {
                if (!external_protocol14(b, game)) return true;
                int rc = external_start_job(ext, game, b->layered.paths_grant, false, false);
                if (rc) external_error(ext, "Prepare game", rc);
                else strcpy(ext->message, "Preparing game files on the SD card…");
            }
        } else return false;
    } else return false;
    return true;
}
