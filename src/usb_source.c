// SPDX-License-Identifier: GPL-2.0-or-later
#include "usb_source.h"
#include "usb/usbms_hs.h"
#include "usb/ffconf.h"
#include "usb/fatfs/ff.h"

#include "usb/fatfs/diskio.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The USB service and this FatFs configuration have one volume per process.
static Mutex volume_lock;
static uintptr_t active, generation;
static FIL cached_file;
static char cached_path[IZ_EXT_PATH];
static const char *volume_format;
static u64 volume_bytes;
static DWORD last_runs;

void iz_usb_volume_label(char *out, size_t capacity) {
    if (!out || !capacity) return;
    mutexLock(&volume_lock);
    const char *format = volume_format;
    const u64 bytes = volume_bytes;
    const DWORD runs = last_runs;
    mutexUnlock(&volume_lock);
    out[0] = 0;
    if (!format || !bytes) return;
    const bool gib = bytes >= (1ull << 30);
    int used = snprintf(out, capacity, "%s · %.1f %s · Ready", format, bytes / (gib ? 1073741824.0 : 1048576.0),
                        gib ? "GiB" : "MiB");
    if (runs > 1 && used > 0 && (size_t)used < capacity)
        snprintf(out + used, capacity - used, " · %u fragments (last index)", (unsigned)runs);
}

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
    case FR_EXIST: return EEXIST;
    case FR_WRITE_PROTECTED: return EROFS;
    case FR_NOT_ENOUGH_CORE: return ENOMEM;
    default: return EIO;
    }
}

static bool valid_path(const char *path, bool allow_root, bool browsing) {
    if (!path || strnlen(path, IZ_EXT_PATH) == IZ_EXT_PATH) return false;
    if (*path == '/') ++path;
    if (!*path) return allow_root;
    for (;;) {
        const size_t n = strcspn(path, "/");
        if (!n || path[n-1] == '.' || path[n-1] == ' ') return false;
        if (browsing) {
            for (size_t i = 0; i < n; ++i) {
                unsigned char c = (unsigned char)path[i];
                if (c < 32 || c == 127 || strchr("\\:\"<>|*?", c)) return false;
            }
        } else {
            char part[256];
            if (n >= sizeof part) return false;
            memcpy(part, path, n);
            part[n] = 0;
            if (!iz_external_component(part)) return false;
        }
        if (!path[n] || (browsing && !path[n+1])) return true;
        path += n + 1;
    }
}

static bool current(void *ctx) { return active && (uintptr_t)ctx == active; }

static int read_directory(void *ctx, const char *path, IzExternalVisit visit, void *user, bool browsing) {
    if (!visit || !valid_path(path, true, browsing)) return EINVAL;
    mutexLock(&volume_lock);
    DIR dir;
    int rc = current(ctx) ? fat_error(f_opendir(&dir, *path ? path : "/")) : ENODEV;
    if (!rc) {
        FILINFO info;
        size_t count = 0;
        while (!(rc = fat_error(f_readdir(&dir, &info))) && info.fname[0]) {
            if (++count > 100000) { rc = E2BIG; break; }
            if (browsing ? !strcmp(info.fname, ".") || !strcmp(info.fname, "..") : !iz_external_component(info.fname))
                continue;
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

static int list(void *ctx, const char *path, IzExternalVisit visit, void *user) {
    return read_directory(ctx, path, visit, user, false);
}

int iz_usb_list_directory(const char *path, IzExternalVisit visit, bool (*cancel)(void *), void *ctx) {
    if (!visit || !valid_path(path, true, true)) return EINVAL;
    IzExternalSource source = {0};
    int rc = iz_usb_source_open_cancellable(&source, cancel, ctx);
    if (rc) return rc;
    rc = read_directory(source.ctx, path, visit, ctx, true);
    int close_rc = iz_usb_source_close(&source);
    return close_rc ? close_rc : rc;
}

// Keep one bounded index alongside the current file. Opening the browser or
// probing a header must not scan a whole drive's allocation table.
static DWORD *run_map;
static bool tried_map;

static FRESULT index_exfat(FIL *file) {
    tried_map = true;
    const FATFS *fs = file->obj.fs;
    if (fs->fs_type != FS_EXFAT || file->obj.stat == 2 || disk_status(fs->pdrv) != STA_PROTECT)
        return FR_OK;
    DWORD words = 512;
    while (words <= 65536) {
        DWORD *map = malloc(words * sizeof(*map));
        if (!map) break; // Use normal FatFs reads if the index does not fit.
        map[0] = words;
        file->cltbl = map;
        FRESULT fr = f_lseek(file, CREATE_LINKMAP);
        file->cltbl = NULL;
        if (fr == FR_OK) {
            // Replace run lengths with exclusive logical ends for binary search.
            DWORD end = 0;
            for (DWORD i = 1; i + 1 < map[0]; i += 2) {
                end += map[i];
                map[i] = end;
            }
            run_map = map;
            last_runs = (map[0] - 2) / 2;
            return FR_OK;
        }
        const DWORD needed = map[0];
        free(map);
        if (fr != FR_NOT_ENOUGH_CORE) return fr;
        if (needed <= words) break;
        words = needed;
    }
    return FR_OK;
}

static FRESULT read_indexed(const FATFS *fs, uint64_t pos, uint8_t *out, size_t bytes) {
    const uint64_t unit = (uint64_t)fs->csize * fs->ssize;
    const DWORD count = (run_map[0] - 2) / 2;
    DWORD lo = 0, hi = count;
    while (lo < hi) {
        DWORD mid = lo + (hi - lo) / 2;
        if (pos / unit < run_map[2 * mid + 1]) hi = mid;
        else lo = mid + 1;
    }
    for (; bytes && lo < count; ++lo) {
        const uint64_t start = lo ? run_map[2 * lo - 1] * unit : 0;
        const uint64_t end = run_map[2 * lo + 1] * unit;
        const DWORD cluster = run_map[2 * lo + 2];
        if (pos < start || pos >= end || cluster < 2 || cluster >= fs->n_fatent)
            return FR_INT_ERR;
        const uint64_t base = (uint64_t)fs->database * fs->ssize + (cluster - 2) * unit;
        while (pos < end && bytes) {
            u32 take = bytes < 1024 * 1024 ? (u32)bytes : 1024 * 1024;
            if (take > end - pos) take = (u32)(end - pos);
            if (usbms_read_volume(base + (pos - start), out, take)) return FR_DISK_ERR;
            bytes -= take;
            out += take;
            pos += take;
        }
    }
    return bytes ? FR_INT_ERR : FR_OK;
}

static int close_cached(void) {
    if (!*cached_path) return 0;
    free(run_map);
    run_map = NULL;
    tried_map = false;
    cached_path[0] = 0;
    return fat_error(f_close(&cached_file));
}

static int read_exact(void *ctx, const char *path, uint64_t expected, uint64_t offset, void *out, size_t size) {
    if (!valid_path(path, false, false) || (size && !out) || offset > expected || size > expected - offset) return EINVAL;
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
    if (!rc && size && !tried_map && expected >= 1024 * 1024 &&
        (size >= 65536 || offset >= 1024 * 1024))
        rc = fat_error(index_exfat(&cached_file));
    if (!rc && run_map) {
        rc = fat_error(read_indexed(cached_file.obj.fs, offset, out, size));
        size = 0;
    }
    if (!rc && size && f_tell(&cached_file) != offset) {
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

static int open_volume(IzExternalSource *out, bool (*cancel)(void *), void *ctx, bool writable) {
    if (!out) return EINVAL;
    if (cancel && cancel(ctx)) return ECANCELED;
    mutexLock(&volume_lock);
    int rc = 0;
    if (active) rc = EBUSY;
    else {
        stop_watching();
        volume_format = NULL;
        last_runs = 0;
        if (hs_needs_restart()) rc = ENOTRECOVERABLE;
        else if (usbms_open(open_service, NULL, 2000)) rc = ENOTSUP;
        else {
            int attach = usbms_attach_cancellable(writable ? 0x4000 : 0x1000, 4, cancel, ctx);
            if (attach) rc = attach == USBMS_NO_DRIVE ? ENODEV : EIO;
            else if (usbms_mount_mode(writable)) rc = EIO;
        }
        if (rc) {
            if (usbms_cancel_observed()) rc = ECANCELED;
            usbms_close();
            if (hs_needs_restart()) rc = ENOTRECOVERABLE;
        } else {
            if (!++generation) ++generation;
            volume_format = usbms_volume_info(&volume_bytes);
            active = generation;
            *out = (IzExternalSource){(void *)active, list, read_exact};
        }
    }
    mutexUnlock(&volume_lock);
    return rc;
}

int iz_usb_source_open_cancellable(IzExternalSource *out, bool (*cancel)(void *), void *ctx) {
    return open_volume(out, cancel, ctx, false);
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

#if defined(__SWITCH__) || defined(IZ_USB_DEVICE_HOST_TEST)
#include "usb_prepared_device.inc"
#endif
