// SPDX-License-Identifier: GPL-2.0-or-later
#include "usb_source.h"
#include "external_pc.h"
#include "usb_import.h"
#include "game_account.h"
#include "usb_prepare.h"
#include "layered/modimport.h"
static void external_stop_watch(ExternalLibrary *ext) {
    if (ext->watching) iz_usb_watch_close();
    ext->watching = ext->watch_attempted = false;
    ext->next_watch = 0;
}

static bool external_cancelled(void *ctx) {
    ExternalLibraryJob *job = ctx;
    return atomic_load_explicit(&job->cancelled, memory_order_relaxed);
}

static bool external_found(const IzExternalGame *game, void *ctx) {
    ExternalLibraryJob *job = ctx;
    if (external_cancelled(job) || job->collect_error) return false;
    if (job->count == job->capacity) {
        size_t next = job->capacity ? job->capacity * 2 : 16;
        if (next < job->capacity || next > SIZE_MAX / sizeof(*job->items)) {
            job->collect_error = EOVERFLOW;
            return false;
        }
        IzExternalGame *items = realloc(job->items, next * sizeof(*items));
        if (!items) {
            job->collect_error = ENOMEM;
            return false;
        }
        job->items = items;
        job->capacity = next;
    }
    job->items[job->count++] = *game;
    return true;
}

static int external_game_order(const void *left, const void *right) {
    const IzExternalGame *a = left, *b = right;
    int by_name = strcasecmp(a->folder, b->folder);
    return by_name ? by_name : strcmp(a->folder, b->folder);
}

static void usb_free_directory(UsbDirectory *dir) {
    for (size_t i = 0; i < dir->count; ++i) free(dir->rows[i].name);
    free(dir->rows);
    *dir = (UsbDirectory){0};
}

static bool usb_collect_row(const char *name, bool directory, uint64_t bytes, void *ctx) {
    ExternalLibraryJob *job = ctx;
    if (external_cancelled(job)) return false;
    UsbDirectory *dir = &job->files;
    // The FAT iterator already limits a directory to 100,000 records.
    if (dir->count == dir->capacity) {
        size_t next = dir->capacity ? dir->capacity * 2 : 32;
        UsbFileRow *rows = realloc(dir->rows, next * sizeof *rows);
        if (!rows) {
            job->collect_error = ENOMEM;
            return false;
        }
        dir->rows = rows;
        dir->capacity = next;
    }
    char *copy = strdup(name);
    if (!copy) {
        job->collect_error = ENOMEM;
        return false;
    }
    dir->rows[dir->count++] = (UsbFileRow){copy, bytes, directory};
    return true;
}

static bool usb_browse_row(const char *name, bool directory, uint64_t bytes, void *ctx) {
    ExternalLibraryJob *job = ctx;
    if (job->mod_picker) {
        if (!directory && !iz_usb_mod_candidate(name)) return true;
        return usb_collect_row(name, directory, bytes, ctx);
    }
    if (directory && !strcmp(name, "exefs")) job->has_usb_exefs = true;
    if (!strcmp(name, "romfs.bin")) job->has_usb_romfs = true;
    if (!job->show_all_files && !directory && !iz_usb_dump_candidate(name)) return true;
    return usb_collect_row(name, directory, bytes, ctx);
}

static bool usb_collect_archive(const char *folder, const char *name, uint64_t bytes, void *ctx) {
    ExternalLibraryJob *owner = ctx;
    if (owner->kind == IZ_EXTERNAL_PC && !iz_usb_nup_candidate(name) && !br_external_image(name)) return true;
    if (!iz_usb_dump_candidate(name)) return true;
    char path[IZ_EXT_PATH];
    const int size = snprintf(path, sizeof path, "%s/%s", strcmp(folder, "/") ? folder : "", name);
    if (size < 0 || (size_t)size >= sizeof path) return true;
    return usb_collect_row(path, false, bytes, ctx);
}

static int usb_file_order(const void *left, const void *right) {
    const UsbFileRow *a = left, *b = right;
    if (a->directory != b->directory) return a->directory ? -1 : 1;
    const int cmp = strcasecmp(a->name, b->name);
    return cmp ? cmp : strcmp(a->name, b->name);
}

static void usb_copy_progress(void *ctx, uint64_t copied, uint64_t total) {
    ExternalLibraryJob *job = ctx;
    atomic_store(&job->copy_total, total);
    atomic_store(&job->copied, copied);
}

static int open_dump_source(ExternalLibraryJob *job, IzExternalSource *src) {
    return job->kind == IZ_EXTERNAL_PC ?
        iz_pc_source_open(src, job->endpoint, external_cancelled, job, job->resolved) :
        iz_usb_source_open_cancellable(src, external_cancelled, job);
}
static int close_dump_source(ExternalLibraryJob *job, IzExternalSource *src) {
    if (job->kind == IZ_EXTERNAL_PC) { iz_pc_source_close(src); return 0; }
    return iz_usb_source_close(src);
}

static int usb_copy_dump(ExternalLibraryJob *job) {
    IzExternalSource source = {0};
    int result = open_dump_source(job, &source);
    if (result) return result;
    result = iz_usb_import_dump(&source, job->file_path, job->copy_name, job->copy_bytes, "sdmc:/Games",
                                external_cancelled, usb_copy_progress, job, job->local_folder);
    const int close_result = close_dump_source(job, &source);
    return result ? (close_result ? close_result : result) : 0;
}

static int usb_import_mod(ExternalLibraryJob *job) {
    IzExternalSource source = {0};
    int result = iz_usb_source_open_cancellable(&source, external_cancelled, job);
    if (result) return result;
    result = iz_usb_copy_mod_archive(&source, job->file_path, job->copy_name, job->copy_bytes, job->mod_data,
                                    external_cancelled, usb_copy_progress, job);
    job->mod_saved = result == 0;
    const int close_result = iz_usb_source_close(&source);
    if (result) return close_result ? close_result : result;

    if (external_cancelled(job)) return ECANCELED;
    atomic_store(&job->mod_installing, true);
    result = iz_modarchive_auto(job->mod_data, job->copy_name, job->mod_program, true,
                                external_cancelled, NULL, job, job->mod_message, sizeof job->mod_message);
    if (result == 0) strcpy(job->mod_message, "This mod is already installed.");
    if (result == 1) strcpy(job->mod_message, "Mod installed. Enable it from Mods.");
    if (result >= 0) return 0;
    return external_cancelled(job) ? ECANCELED : EBADMSG;
}

static int usb_check_game(ExternalLibraryJob *job) {
    char path[IZ_EXT_PATH];
    const int size = snprintf(path, sizeof path, "%s/%s", strcmp(job->file_path, "/") ? job->file_path : "",
                              job->copy_name);
    if (size < 0 || (size_t)size >= sizeof path) return ENAMETOOLONG;
    IzExternalSource usb = {0};
    int result = open_dump_source(job, &usb);
    if (result) return result;
    IzUsbDumpReader *reader = NULL;
    NupSource source;
    result = iz_usb_nup_reader_open(&usb, path, external_cancelled, job, &reader, &source);
    if (!result) {
        Nup nup;
        if (!nup_open(&nup, source, NULL)) result = EBADMSG;
        else {
            const NupPackage *layers[NUP_PACKAGE_LIMIT];
            const size_t count = nup_layers(&nup, layers);
            uint64_t title = 0;
            if (!nup_program(&nup, layers, count, &title) || !title) result = EBADMSG;
            if (!result) {
                job->chosen.title = title;
                job->startup_account = iz_nup_startup_account(&nup, layers, count);
                int written = job->kind == IZ_EXTERNAL_PC ?
                    snprintf(job->local_folder, sizeof job->local_folder, "pc:/%s/%016llx%s",
                             job->resolved, (unsigned long long)title, path) :
                    snprintf(job->local_folder, sizeof job->local_folder, "usb:/%016llx%s",
                                       (unsigned long long)title, path);
                if (written < 0 || (size_t)written >= sizeof job->local_folder) result = ENAMETOOLONG;
            }
        }
        nup_close(&nup);
    }
    iz_usb_nup_reader_close(reader);
    const int close_result = close_dump_source(job, &usb);
    return close_result ? close_result : result;
}

static void usb_prepare_progress(void *ctx, const IzLayeredProgress *progress) {
    ExternalLibraryJob *job = ctx;
    UsbPreparePhase phase = USB_PREPARE_ARCHIVE;
    if (!strcmp(progress->stage, IZ_USB_STAGE_SPACE)) phase = USB_PREPARE_SPACE;
    else if (!strcmp(progress->stage, IZ_USB_STAGE_READ)) phase = USB_PREPARE_READ;
    else if (!strcmp(progress->stage, IZ_USB_STAGE_UNPACK)) phase = USB_PREPARE_UNPACK;
    else if (!strcmp(progress->stage, IZ_USB_STAGE_WRITE)) phase = USB_PREPARE_WRITE;
    else if (!strcmp(progress->stage, IZ_USB_STAGE_FLUSH)) phase = USB_PREPARE_FLUSH;
    else if (!strcmp(progress->stage, IZ_USB_STAGE_VERIFY)) phase = USB_PREPARE_VERIFY;
    else if (!strcmp(progress->stage, IZ_USB_STAGE_COMMIT)) phase = USB_PREPARE_COMMIT;
    else if (!strcmp(progress->stage, IZ_USB_STAGE_SD_SPACE)) phase = USB_PREPARE_SD_SPACE;
    else if (!strcmp(progress->stage, IZ_USB_STAGE_SD_EXEFS)) phase = USB_PREPARE_SD_EXEFS;
    else if (!strcmp(progress->stage, IZ_USB_STAGE_SD_WRITE)) phase = USB_PREPARE_SD_WRITE;
    else if (!strcmp(progress->stage, IZ_USB_STAGE_SD_FLUSH)) phase = USB_PREPARE_SD_FLUSH;
    else if (!strcmp(progress->stage, IZ_USB_STAGE_SD_VERIFY)) phase = USB_PREPARE_SD_VERIFY;

    const uint64_t now = armGetSystemTick();
    if (progress->done != atomic_load(&job->copied) || phase != (UsbPreparePhase)atomic_load(&job->prepare_phase))
        atomic_store(&job->prepare_activity_tick, now);
    usb_copy_progress(ctx, progress->done, progress->total);
    atomic_store(&job->prepare_phase, phase);
    if (!progress->done || !job->rate_at || progress->done < job->rate_bytes) {
        job->rate_at = now;
        job->rate_bytes = progress->done;
        atomic_store(&job->prepare_bytes_per_second, 0);
    } else if (now - job->rate_at >= armNsToTicks(1000000000)) {
        const double seconds = (double)(now - job->rate_at) / armNsToTicks(1000000000);
        atomic_store(&job->prepare_bytes_per_second, (uint64_t)((progress->done - job->rate_bytes) / seconds));
        job->rate_at = now;
        job->rate_bytes = progress->done;
    }
}

static void external_worker(void *ctx) {
    ExternalLibraryJob *job = ctx;
    if (job->file_action == USB_FILE_REMOVE_UNFINISHED) {
        job->result = iz_usb_remove_unfinished(job->file_path, job->copy_name, external_cancelled, job);
    } else if (job->file_action == USB_FILE_PREPARE_SWITCH) {
        job->result = iz_usb_prepare_switch(job->file_path, job->copy_name, job->prep_app, job->prep_confirmation,
                                           external_cancelled, usb_prepare_progress, job, &job->prep_result, job->local_folder);
    } else if (job->file_action == USB_FILE_INSTALL_ROMFS) {
        job->result = iz_usb_install_romfs(&job->chosen, external_cancelled, usb_prepare_progress, job,
                                          &job->prep_result, job->local_folder);
    } else if (job->file_action == USB_FILE_IMPORT_MOD) {
        job->result = usb_import_mod(job);
    } else if (job->file_action == USB_FILE_PLAY_NUP) {
        job->result = usb_check_game(job);
    } else if (job->copy_name[0]) {
        job->result = usb_copy_dump(job);
    } else if (job->file_path[0]) {
        job->result = iz_usb_list_directory(job->file_path, usb_browse_row, external_cancelled, job);
        if (job->collect_error && job->result == ECANCELED) job->result = job->collect_error;
        if (!job->result && job->files.count > 1)
            qsort(job->files.rows, job->files.count, sizeof *job->files.rows, usb_file_order);
    } else if (job->options_only) {
        job->result = iz_external_read_options(job->kind, job->endpoint, &job->chosen, external_cancelled, job, &job->options);
    } else if (job->preparing) {
        job->result = iz_external_image_probe(&job->observed, &job->iz2s_fast7_on_sd);
        if (!job->result && !iz_path_same_host(job->grant, job->observed)) {
            if (job->grant_confirmed) job->result = ESTALE;
            else job->needs_grant = true;
        }
        if (!job->result && !job->needs_grant && !external_cancelled(job)) {
            job->checked_host = true;
            job->result = iz_external_prepare_measured(job->kind, job->endpoint, &job->chosen, external_cancelled,
                                          job, job->local_folder, sizeof job->local_folder, &job->speed);
            if (!job->result && !job->local_folder[0]) job->result = EIO;
        }
    } else {
        job->result = iz_external_browse(job->kind, job->endpoint, external_cancelled, external_found,
                                         usb_collect_archive,
                                         job, &job->invalid, job->resolved);
        if (job->collect_error) job->result = job->collect_error;
        if (!job->result && job->kind == IZ_EXTERNAL_PC && !job->resolved[0]) job->result = EHOSTUNREACH;
        if (!job->result && !external_cancelled(job) && job->count > 1)
            qsort(job->items, job->count, sizeof(*job->items), external_game_order);
        if (!job->result && job->files.count > 1)
            qsort(job->files.rows, job->files.count, sizeof(*job->files.rows), usb_file_order);
    }
    if (job->kind == IZ_EXTERNAL_USB && !job->result && !job->needs_grant && !external_cancelled(job))
        iz_usb_volume_label(job->usb_volume, sizeof job->usb_volume);
    atomic_store_explicit(&job->finished, true, memory_order_release);
}

static int external_start(ExternalLibrary *ext, const IzExternalGame *game, IzPathHost grant, bool confirmed,
                          bool options_only, const UsbFileRow *file, const char *folder,
                          UsbFileAction file_action, const char *self) {
    if (ext->job) return EBUSY;
    external_stop_watch(ext);
    ExternalLibraryJob *job = calloc(1, sizeof(*job));
    if (!job) return ENOMEM;
    atomic_init(&job->finished, false);
    atomic_init(&job->cancelled, false);
    atomic_init(&job->copied, 0);
    atomic_init(&job->mod_installing, false);
    atomic_init(&job->copy_total, 0);
    atomic_init(&job->prepare_phase, USB_PREPARE_EXISTING);
    atomic_init(&job->prepare_bytes_per_second, 0);
    atomic_init(&job->prepare_activity_tick, armGetSystemTick());
    if (file) {
        snprintf(job->copy_name, sizeof job->copy_name, "%s", file->name);
        job->copy_bytes = file->bytes;
        job->file_action = file_action;
        if (file_action == USB_FILE_IMPORT_MOD) {
            job->mod_program = ext->mod_program;
            strcpy(job->mod_data, ext->mod_data);
        }
        if (file_action == USB_FILE_PREPARE_SWITCH) {
            snprintf(job->prep_app, sizeof job->prep_app, "%s", self);
            strcpy(job->prep_confirmation, ext->prep_confirmation);
        }
    }
    job->kind = ext->kind;
    job->show_all_files = ext->show_all_files;
    job->mod_picker = ext->mod_picker;
    if (!game) strcpy(job->file_path, folder ? folder : ext->file_path);
    job->grant = grant;
    job->grant_confirmed = confirmed;
    job->options_only = options_only;
    job->preparing = game && !options_only && !file;
    if (game) job->chosen = *game;
    if (job->kind == IZ_EXTERNAL_PC) {
        strcpy(job->endpoint, (game || file) ? ext->resolved : ext->pc_address);
        if (!iz_network_acquire()) {
            free(job);
            return ENETDOWN;
        }
    }
    Result rc = threadCreate(&job->thread, external_worker, job, NULL, 0x40000, 0x32, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&job->thread);
        if (R_FAILED(rc)) threadClose(&job->thread);
    }
    if (R_FAILED(rc)) {
        if (job->kind == IZ_EXTERNAL_PC) iz_network_release();
        free(job);
        return EAGAIN;
    }
    bool sleep_disabled;
    job->restore_sleep = file && file_action != USB_FILE_PLAY_NUP &&
        R_SUCCEEDED(appletIsAutoSleepDisabled(&sleep_disabled)) && !sleep_disabled &&
        R_SUCCEEDED(appletSetAutoSleepDisabled(true));
    ext->job = job;
    return 0;
}

static int external_start_job(ExternalLibrary *ext, const IzExternalGame *game, IzPathHost grant, bool confirmed, bool options_only) {
    return external_start(ext, game, grant, confirmed, options_only, NULL, NULL, USB_FILE_COPY, NULL);
}

static void external_remember(ExternalLibrary *ext) {
    if (ext->selected >= external_total(ext)) return;
    ExternalLibraryFocus *focus = &ext->focus[ext->kind];
    if (ext->selected < ext->count) {
        const IzExternalGame *game = &ext->items[ext->selected];
        focus->title = game->title;
        focus->bytes = game->image_bytes;
        focus->npdm_bytes = game->npdm_bytes;
        focus->parts = game->parts;
        focus->kind = game->kind;
        strcpy(focus->folder, game->folder);
    } else {
        const UsbFileRow *file = &ext->archives.rows[ext->selected - ext->count];
        focus->title = 0;
        focus->bytes = file->bytes;
        strcpy(focus->folder, file->name);
    }
    strcpy(focus->endpoint, ext->resolved);
}

static void external_adopt(ExternalLibrary *ext, ExternalLibraryJob *job) {
    free(ext->items);
    ext->items = job->items;
    job->items = NULL;
    ext->count = job->count;
    usb_free_directory(&ext->archives);
    ext->archives = job->files;
    job->files = (UsbDirectory){0};
    ext->invalid = job->invalid;
    strcpy(ext->resolved, job->resolved);
    ext->selected = 0;
    const ExternalLibraryFocus *focus = &ext->focus[job->kind];
    // USB paths can be reused by a different drive. Match the metadata
    // already collected by this scan without reading the image again.
    if (strcmp(focus->endpoint, ext->resolved)) return;
    if (!focus->title) {
        for (size_t i = 0; i < ext->archives.count; ++i) {
            const UsbFileRow *file = &ext->archives.rows[i];
            if (file->bytes == focus->bytes && !strcmp(file->name, focus->folder)) {
                ext->selected = ext->count + i;
                break;
            }
        }
        return;
    }
    for (size_t i = 0; i < ext->count; i++) {
        const IzExternalGame *game = &ext->items[i];
        if (game->title == focus->title && game->kind == focus->kind && game->parts == focus->parts &&
            game->image_bytes == focus->bytes && game->npdm_bytes == focus->npdm_bytes &&
            !strcmp(game->folder, focus->folder)) {
            ext->selected = i;
            break;
        }
    }
}

static void external_cancel(ExternalLibrary *ext) {
    external_stop_watch(ext);
    if (ext->job) atomic_store_explicit(&ext->job->cancelled, true, memory_order_relaxed);
    ext->rescan = false;
}

static ExternalLibraryJob *external_join(ExternalLibrary *ext) {
    ExternalLibraryJob *job = ext->job;
    threadWaitForExit(&job->thread);
    threadClose(&job->thread);
    if (job->restore_sleep) appletSetAutoSleepDisabled(false);
    if (job->kind == IZ_EXTERNAL_PC) iz_network_release();
    ext->job = NULL;
    return job;
}

static void external_dispose_job(ExternalLibraryJob *job) {
    usb_free_directory(&job->files);
    free(job->items);
    free(job);
}

static void external_close(ExternalLibrary *ext) {
    external_cancel(ext);
    if (ext->job) external_dispose_job(external_join(ext));
    if (ext->review) external_dispose_job(ext->review);
    usb_free_directory(&ext->files);
    usb_free_directory(&ext->archives);
    free(ext->items);
}
