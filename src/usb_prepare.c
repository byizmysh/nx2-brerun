// SPDX-License-Identifier: GPL-2.0-or-later
#include "usb_prepare.h"
#include "usb_source.h"
#include "settings.h"
#include "switch_archive.h"
#include "layered/external_image.h"
#include "layered/upstream/lfs_run.h"

#include <errno.h>
#include <dirent.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

#define USB_SWITCH1 IZ_USB_PREPARED_PREFIX "Games/Switch1"
#define SD_USB_IMPORTS "sdmc:/" IZ_USB_SD_LIBRARY

bool iz_usb_prepare_candidate(const char *name) {
    if (!iz_external_component(name) || name[0] == '.' || name[0] == ' ') return false;
    const IzArchiveKind kind = iz_archive_kind(name, NULL);
    return (kind == IZ_ARCHIVE_NSP || kind == IZ_ARCHIVE_XCI) && iz_archive_first(name);
}

static int ensure_directory(const char *path) {
    if (mkdir(path, 0777) && errno != EEXIST) return errno;
    struct stat status;
    if (lstat(path, &status)) return errno;
    return S_ISDIR(status.st_mode) ? 0 : ENOTDIR;
}

static int ensure_sd_imports(void) {
    int error = ensure_directory("sdmc:/Games");
    if (!error) error = ensure_directory("sdmc:/Games/Switch1");
    if (!error) error = ensure_directory(SD_USB_IMPORTS);
    return error;
}

static int wait_preparation(bool (*cancel)(void *), void (*progress)(void *, const IzLayeredProgress *),
                            void *ctx, IzLayeredProgress *result) {
    do {
        if (cancel && cancel(ctx)) iz_layered_cancel();
        iz_layered_poll(result);
        if (progress) progress(ctx, result);
        if (!result->finished) svcSleepThread(50000000);
    } while (!result->finished);
    iz_layered_clear();
    return result->error[0] ? result->cancelled ? ECANCELED : EIO : 0;
}

int iz_usb_prepare_switch(const char *folder, const char *name, const char *self,
                          const char *confirmed, bool (*cancel)(void *),
                          void (*progress)(void *, const IzLayeredProgress *), void *ctx,
                          IzLayeredProgress *result, char installed[512]) {
    *result = (IzLayeredProgress){0};
    installed[0] = 0;
    if (!folder || folder[0] != '/' || !iz_usb_prepare_candidate(name)) return EINVAL;
    if (lfs_in_place()) return EBUSY;
    if (cancel && cancel(ctx)) return ECANCELED;
    char archive[512], target[512];
    int length = snprintf(archive, sizeof archive, IZ_USB_PREPARED_DEVICE ":%s/%s",
                          strcmp(folder, "/") ? folder : "", name);
    if (length < 0 || (size_t)length >= sizeof archive) return ENAMETOOLONG;
    size_t base;
    iz_archive_kind(name, &base);
    const int stem_len = (int)base - 4;
    if ((size_t)stem_len + sizeof(" - RomFS") > 256) return ENAMETOOLONG;
    length = snprintf(target, sizeof target, SD_USB_IMPORTS "/%.*s - RomFS", stem_len, name);
    if (length < 0 || (size_t)length >= sizeof target) return ENAMETOOLONG;

    IzExternalSource usb = {0};
    int error = iz_usb_preparation_read_only(&usb, cancel, ctx);
    if (error) return error;
    if (!confirmed || !*confirmed) {
        struct stat status;
        if (!lstat(target, &status)) {
            IzLayeredMetadata metadata;
            const bool match = S_ISDIR(status.st_mode) && iz_layered_folder(target, &metadata) &&
                (metadata.kind == 1 || metadata.kind == 4) &&
                iz_layered_usb_archive_ready(archive, target, metadata.title);
            const int close_error = iz_usb_preparation_close(&usb);
            if (close_error) return close_error;
            if (cancel && cancel(ctx)) return ECANCELED;
            if (!match) {
                strcpy(result->error, "The destination already exists on microSD and could not be matched to this archive. Its files were kept.");
                return EEXIST;
            }
            strcpy(installed, target);
            return 0;
        }
        if (errno != ENOENT) {
            error = errno;
            const int close_error = iz_usb_preparation_close(&usb);
            return close_error ? close_error : error;
        }
    }
    char keys[512];
    if (!iz_find_import_keys(self, keys, sizeof keys)) {
        strcpy(result->error, "A readable prod.keys is required on the SD card to prepare a Switch 1 archive.");
        error = EINVAL;
    }
    if (cancel && cancel(ctx)) error = ECANCELED;
    if (!error) error = ensure_sd_imports();
    if (!error) {
        const bool resumed = confirmed && *confirmed;
        const bool started = resumed ?
            iz_layered_recover_archive(archive, target, keys, 0, confirmed, result->error, sizeof result->error) :
            iz_layered_unpack(archive, target, keys, 0, result->error, sizeof result->error);
        if (!started) error = EINVAL;
        else error = wait_preparation(cancel, progress, ctx, result);
    }
    if (!error) strcpy(installed, target);
    const int close_error = iz_usb_preparation_close(&usb);
    return close_error ? close_error : error;
}

int iz_usb_install_romfs(const IzExternalGame *game, bool (*cancel)(void *),
                         void (*progress)(void *, const IzLayeredProgress *), void *ctx,
                         IzLayeredProgress *result, char installed[512]) {
    *result = (IzLayeredProgress){0};
    installed[0] = 0;
    if (!game || (game->title && (game->title >> 56 != 1 || (game->kind != 1 && game->kind != 4))) ||
        !memchr(game->folder, 0, sizeof game->folder) || game->folder[0] != '/') return EINVAL;
    if (lfs_in_place()) return EBUSY;
    char source[512], target[512];
    const char *leaf = strrchr(game->folder, '/') + 1;
    if (!*leaf) leaf = "USB game";
    if (!iz_external_component(leaf)) return EINVAL;
    const size_t size = strlen(leaf), suffix = sizeof(" - Prepared") - 1;
    const size_t stem = size > suffix && !strcmp(leaf + size - suffix, " - Prepared") ? size - suffix : size;
    if (stem + sizeof(" - RomFS") > 256) return ENAMETOOLONG;
    const int src_len = snprintf(source, sizeof source, IZ_USB_PREPARED_DEVICE ":%s", game->folder);
    const int dst_len = snprintf(target, sizeof target, SD_USB_IMPORTS "/%.*s - RomFS", (int)stem, leaf);
    if (src_len < 0 || (size_t)src_len >= sizeof source || dst_len < 0 || (size_t)dst_len >= sizeof target)
        return ENAMETOOLONG;

    IzExternalSource usb = {0};
    int error = iz_usb_preparation_read_only(&usb, cancel, ctx);
    if (error) return error;
    IzExternalGame actual = {0};
    error = iz_external_game_at(&usb, game->folder, &actual);
    if (!error && (actual.title >> 56 != 1 || (actual.kind != 1 && actual.kind != 4))) {
        strcpy(result->error, "Select a prepared Switch 1 folder to install it on microSD.");
        error = ENOTSUP;
    }
    if (!error && game->title &&
        (actual.title != game->title || actual.kind != game->kind || actual.image_bytes != game->image_bytes ||
                   actual.parts != game->parts || actual.npdm_bytes != game->npdm_bytes)) error = ESTALE;
    if (!error) {
        error = iz_external_image_layout(&usb, &actual, false);
        if (error == ENOTSUP) strcpy(result->error, "This folder contains extra RomFS or ExeFS layers. Copy the complete folder to SD to keep them.");
    }
    IzLayeredMetadata metadata;
    if (!error && (!iz_layered_folder(source, &metadata) || metadata.title != actual.title ||
                   metadata.kind != actual.kind || metadata.bytes != actual.image_bytes ||
                   metadata.romfs_parts != actual.parts)) {
        error = EBADMSG;
        strcpy(result->error, "The files do not describe the selected prepared Switch 1 game.");
    }
    if (!error && cancel && cancel(ctx)) error = ECANCELED;
    if (!error) error = ensure_sd_imports();
    if (!error) {
        if (!metadata.name[0] || !strcmp(metadata.name, "Game"))
            snprintf(metadata.name, sizeof metadata.name, "%.*s", (int)stem, leaf);
        if (!iz_layered_copy_usb_romfs(source, target, &metadata, result->error, sizeof result->error)) error = EINVAL;
        else error = wait_preparation(cancel, progress, ctx, result);
    }
    const int close_error = iz_usb_preparation_close(&usb);
    if (!error) strcpy(installed, target);
    return close_error ? close_error : error;
}

bool iz_usb_unfinished_name(const char *folder, const char *name) {
    if (!folder || strcmp(folder, "/Games/Switch1") || !name) return false;
    static const char scratch[] = ".unpacking-archive-";
    static const char retained[] = ".brerun-archive-recovered-";
    const char *stamp = NULL;
    if (!strncmp(name, scratch, sizeof scratch - 1)) {
        const char *hash = name + sizeof scratch - 1;
        if (strspn(hash, "0123456789abcdef") != 16 || hash[16] != '-') return false;
        stamp = hash + 17;
    } else if (!strncmp(name, retained, sizeof retained - 1)) stamp = name + sizeof retained - 1;
    if (!stamp) return false;
    const size_t digits = strspn(stamp, "0123456789");
    return digits > 0 && digits <= 20 && !stamp[digits];
}

static int remove_work(const char *path, unsigned depth, bool (*cancel)(void *), void *ctx) {
    if (depth > 8) return ENAMETOOLONG;
    struct stat status;
    if (lstat(path, &status)) return errno;
    if (!S_ISDIR(status.st_mode)) return unlink(path) ? errno : 0;
    for (;;) {
        if (cancel && cancel(ctx)) return ECANCELED;
        DIR *dir = opendir(path);
        if (!dir) return errno;
        char child[512] = {0};
        int error = 0;
        for (;;) {
            errno = 0;
            const struct dirent *entry = readdir(dir);
            if (!entry) {
                error = errno;
                break;
            }
            if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
            const int length = snprintf(child, sizeof child, "%s/%s", path, entry->d_name);
            if (length < 0 || (size_t)length >= sizeof child) error = ENAMETOOLONG;
            break;
        }
        if (closedir(dir) && !error) error = errno;
        if (error) return error;
        if (!child[0]) return rmdir(path) ? errno : 0;
        error = remove_work(child, depth + 1, cancel, ctx);
        if (error) return error;
    }
}

int iz_usb_remove_unfinished(const char *folder, const char *name, bool (*cancel)(void *), void *ctx) {
    if (!iz_usb_unfinished_name(folder, name)) return EINVAL;
    if (lfs_in_place()) return EBUSY;
    if (cancel && cancel(ctx)) return ECANCELED;
    char path[512];
    const int length = snprintf(path, sizeof path, USB_SWITCH1 "/%s", name);
    if (length < 0 || (size_t)length >= sizeof path) return ENAMETOOLONG;
    IzExternalSource usb = {0};
    int error = iz_usb_preparation_open(&usb);
    if (error) return error;
    struct stat status;
    if (lstat(path, &status)) error = errno;
    else if (!S_ISDIR(status.st_mode)) error = ENOTDIR;
    else error = remove_work(path, 0, cancel, ctx);
    if (!error && !iz_usb_preparation_commit()) error = EIO;
    const int close_error = iz_usb_preparation_close(&usb);
    return close_error ? close_error : error;
}
