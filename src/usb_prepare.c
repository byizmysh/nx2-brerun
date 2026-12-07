// SPDX-License-Identifier: GPL-2.0-or-later
#include "usb_prepare.h"
#include "usb_source.h"
#include "settings.h"
#include "switch_archive.h"
#include "layered/upstream/lfs_run.h"

#include <errno.h>
#include <dirent.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

#define USB_SWITCH1 IZ_USB_PREPARED_PREFIX "Games/Switch1"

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

int iz_usb_prepare_switch(const char *folder, const char *name, const char *self,
                          const char *confirmed, bool (*cancel)(void *),
                          void (*progress)(void *, const IzLayeredProgress *), void *ctx,
                          IzLayeredProgress *result, IzExternalGame *ready_game) {
    *result = (IzLayeredProgress){0};
    *ready_game = (IzExternalGame){0};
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
    if ((size_t)stem_len + sizeof(" - Prepared") > 255) return ENAMETOOLONG;
    length = snprintf(target, sizeof target, USB_SWITCH1 "/%.*s - Prepared", stem_len, name);
    if (length < 0 || (size_t)length >= sizeof target) return ENAMETOOLONG;

    IzExternalSource usb = {0};
    int error = iz_usb_preparation_open(&usb);
    if (error) return error;
    const char *ready = target + sizeof(IZ_USB_PREPARED_DEVICE);
    if (!confirmed || !*confirmed) {
        struct stat status;
        IzExternalGame existing = {0};
        if (!lstat(target, &status)) {
            error = S_ISDIR(status.st_mode) ? iz_external_game_at(&usb, ready, &existing) : ENOTDIR;
            if (!error && !iz_layered_usb_archive_ready(archive, target, existing.title)) {
                strcpy(result->error, "A USB game already uses this folder. The archive or update could not be matched. Open the game from USB drive.");
                error = EEXIST;
            } else if (error == ENOENT || error == EBADMSG || error == ENOTDIR) {
                strcpy(result->error, "The destination already exists and is not a playable USB game. Inspect it in USB files.");
            }
            const int close_error = iz_usb_preparation_close(&usb);
            if (close_error) return close_error;
            if (cancel && cancel(ctx)) return ECANCELED;
            if (error) return error;
            *ready_game = existing;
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
    if (!error) error = ensure_directory(IZ_USB_PREPARED_PREFIX "Games");
    if (!error) error = ensure_directory(USB_SWITCH1);
    if (!error) {
        const bool resumed = confirmed && *confirmed;
        const bool started = resumed ?
            iz_layered_recover_archive(archive, target, keys, 0, confirmed, result->error, sizeof result->error) :
            iz_layered_unpack(archive, target, keys, 0, result->error, sizeof result->error);
        if (!started) error = EINVAL;
        else {
            do {
                if (cancel && cancel(ctx)) iz_layered_cancel();
                iz_layered_poll(result);
                if (progress) progress(ctx, result);
                if (!result->finished) svcSleepThread(50000000);
            } while (!result->finished);
            iz_layered_clear();
            if (result->error[0]) error = result->cancelled ? ECANCELED : EIO;
        }
    }
    if (!error) {
        IzExternalGame game = {0};
        error = iz_external_game_at(&usb, ready, &game);
        if (error) strcpy(result->error, "Could not read the finished ExeFS and RomFS as a USB game.");
        else {
            *ready_game = game;
            snprintf(result->stage, sizeof result->stage, "Ready in USB games");
        }
    }
    const int close_error = iz_usb_preparation_close(&usb);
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
