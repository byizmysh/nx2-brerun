// SPDX-License-Identifier: GPL-2.0-or-later
#include "usb_prepare.h"
#include "usb_source.h"
#include "settings.h"
#include "switch_archive.h"
#include "layered/upstream/lfs_run.h"

#include <errno.h>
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
                          IzLayeredProgress *result) {
    *result = (IzLayeredProgress){0};
    if (!folder || folder[0] != '/' || !iz_usb_prepare_candidate(name)) return EINVAL;
    if (lfs_in_place()) return EBUSY;
    if (cancel && cancel(ctx)) return ECANCELED;
    char keys[512];
    if (!iz_find_import_keys(self, keys, sizeof keys)) {
        strcpy(result->error, "A readable prod.keys is required on the SD card to prepare a Switch 1 archive.");
        return EINVAL;
    }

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
        const char *ready = target + sizeof(IZ_USB_PREPARED_DEVICE);
        error = iz_external_game_at(&usb, ready, &game);
        if (error) strcpy(result->error, "Could not read the finished ExeFS and RomFS as a USB game.");
        else snprintf(result->stage, sizeof result->stage, "Ready in USB games");
    }
    const int close_error = iz_usb_preparation_close(&usb);
    return close_error ? close_error : error;
}
