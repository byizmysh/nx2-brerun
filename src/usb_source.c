// SPDX-License-Identifier: GPL-2.0-or-later
#include "usb_source.h"
#include "usb/usbms_hs.h"
#include "usb/ffconf.h"
#include "usb/fatfs/ff.h"

#include <errno.h>
#include <string.h>

// The USB service and this FatFs configuration have one volume per process.
static Mutex volume_lock;
static uintptr_t active, generation;
static FIL cached_file;
static char cached_path[IZ_EXT_PATH];

static int fat_error(FRESULT result) {
    if (result != FR_OK && usbms_cancel_observed()) return ECANCELED;
    switch (result) {
    case FR_OK: return 0;
    case FR_NO_FILE: case FR_NO_PATH: return ENOENT;
    case FR_INVALID_NAME: case FR_INVALID_PARAMETER: return EINVAL;
    case FR_INVALID_OBJECT: case FR_NOT_READY: return ENODEV;
    case FR_NO_FILESYSTEM: return ENOTSUP;
    case FR_TIMEOUT: return ETIMEDOUT;
    case FR_DENIED: return EACCES;
    case FR_NOT_ENOUGH_CORE: return ENOMEM;
    default: return EIO;
    }
}

static bool valid_path(const char *path, bool allow_root) {
    if (!path || strnlen(path, IZ_EXT_PATH) == IZ_EXT_PATH) return false;
    if (*path == '/') ++path;
    if (!*path) return allow_root;
    for (;;) {
        const char *separator = strchr(path, '/');
        size_t n = separator ? (size_t)(separator - path) : strlen(path);
        char part[256];
        if (!n || n >= sizeof part) return false;
        memcpy(part, path, n);
        part[n] = 0;
        if (!iz_external_component(part)) return false;
        if (!separator) return true;
        path = separator + 1;
    }
}

static bool current(void *ctx) { return active && (uintptr_t)ctx == active; }

static int list(void *ctx, const char *path, IzExternalVisit visit, void *user) {
    if (!visit || !valid_path(path, true)) return EINVAL;
    mutexLock(&volume_lock);
    DIR dir;
    int rc = current(ctx) ? fat_error(f_opendir(&dir, *path ? path : "/")) : ENODEV;
    if (!rc) {
        FILINFO info;
        size_t count = 0;
        while (!(rc = fat_error(f_readdir(&dir, &info))) && info.fname[0]) {
            if (++count > 100000) { rc = E2BIG; break; }
            if (!iz_external_component(info.fname)) continue;
            bool folder = (info.fattrib & AM_DIR) != 0;
            // Each iterator owns its DIR. A visitor can open files, traverse a
            // subdirectory, cancel, or close and reopen the entire volume.
            mutexUnlock(&volume_lock);
            bool more = visit(info.fname, folder, folder ? 0 : info.fsize, user);
            mutexLock(&volume_lock);
            if (!current(ctx)) { rc = ENODEV; break; }
            if (!more) { rc = ECANCELED; break; }
        }
        if (current(ctx)) {
            int close_rc = fat_error(f_closedir(&dir));
            if (!rc) rc = close_rc;
        }
    }
    mutexUnlock(&volume_lock);
    return rc;
}

static int close_cached(void) {
    if (!*cached_path) return 0;
    cached_path[0] = 0;
    return fat_error(f_close(&cached_file));
}

static int read_exact(void *ctx, const char *path, uint64_t expected, uint64_t offset, void *out, size_t size) {
    if (!valid_path(path, false) || (size && !out) || offset > expected || size > expected - offset) return EINVAL;
    mutexLock(&volume_lock);
    if (!current(ctx)) {
        mutexUnlock(&volume_lock);
        return ENODEV;
    }
    int rc = 0;
    // Keep the cursor between chunks of a sequential import. Reopening for
    // every chunk would walk the FAT from the beginning of a large image.
    if (strcmp(path, cached_path)) {
        rc = close_cached();
        if (!rc) rc = fat_error(f_open(&cached_file, path, FA_READ));
        if (!rc) strcpy(cached_path, path);
    }
    if (!rc && f_size(&cached_file) != expected) rc = EIO;
    if (!rc && f_tell(&cached_file) != offset) {
        rc = fat_error(f_lseek(&cached_file, offset));
        if (!rc && f_tell(&cached_file) != offset) rc = EIO;
    }
    uint8_t *p = out;
    while (!rc && size) {
        UINT chunk = size > 1024 * 1024 ? 1024 * 1024 : (UINT)size;
        UINT got = 0;
        rc = fat_error(f_read(&cached_file, p, chunk, &got));
        if (!rc && got != chunk) rc = EIO;
        if (!rc) { p += chunk; size -= chunk; }
    }
    if (rc) close_cached();
    mutexUnlock(&volume_lock);
    return rc;
}

static Result open_service(Service *out) { return smGetService(out, "usb:hs"); }

static bool watching;

static void stop_watching(void) {
    if (watching) usbms_close();
    watching = false;
}
int iz_usb_watch_drive(bool first) {
    mutexLock(&volume_lock);
    int rc = -1;
    if (!active && first && !watching) {
        if (!usbms_open(open_service, NULL, 0)) watching = true;
        else usbms_close();
    }
    if (watching) {
        rc = hs_watch_drive(first);
        if (rc < 0) stop_watching();
    }
    mutexUnlock(&volume_lock);
    return rc;
}
void iz_usb_watch_close(void) {
    mutexLock(&volume_lock);
    stop_watching();
    mutexUnlock(&volume_lock);
}

int iz_usb_source_open_cancellable(IzExternalSource *out, bool (*cancel)(void *), void *ctx) {
    if (!out) return EINVAL;
    if (cancel && cancel(ctx)) return ECANCELED;
    mutexLock(&volume_lock);
    int rc = 0;
    if (active) rc = EBUSY;
    else {
        stop_watching();
        if (hs_needs_restart()) rc = ENOTRECOVERABLE;
        else if (usbms_open(open_service, NULL, 2000)) rc = ENOTSUP;
        else {
            int attach = usbms_attach_cancellable(0x1000, 4, cancel, ctx);
            if (attach) rc = attach == USBMS_NO_DRIVE ? ENODEV : EIO;
            else if (usbms_mount()) rc = EIO;
        }
        if (rc) {
            if (usbms_cancel_observed()) rc = ECANCELED;
            usbms_close();
            if (hs_needs_restart()) rc = ENOTRECOVERABLE;
        } else {
            if (!++generation) ++generation;
            active = generation;
            *out = (IzExternalSource){(void *)active, list, read_exact};
        }
    }
    mutexUnlock(&volume_lock);
    return rc;
}

int iz_usb_source_open(IzExternalSource *out) {
    return iz_usb_source_open_cancellable(out, NULL, NULL);
}

int iz_usb_source_close(IzExternalSource *source) {
    if (!source) return 0;
    int rc = 0;
    mutexLock(&volume_lock);
    if (current(source->ctx)) {
        close_cached();
        usbms_close();
        if (hs_needs_restart()) rc = ENOTRECOVERABLE;
        active = 0;
    }
    *source = (IzExternalSource){0};
    mutexUnlock(&volume_lock);
    return rc;
}
