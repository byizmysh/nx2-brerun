// SPDX-License-Identifier: GPL-2.0-or-later
#include <sys/iosupport.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <fcntl.h>
#include <limits.h>
#include <time.h>
#include "usb/fatfs/diskio.h"

static const char *device_path(const char *path) {
    if (!strncmp(path, IZ_USB_PREPARED_DEVICE ":", sizeof(IZ_USB_PREPARED_DEVICE))) path += sizeof(IZ_USB_PREPARED_DEVICE);
    return path[0] == '/' && valid_path(path, true, true) ? path : NULL;
}

static int device_errno(struct _reent *reent, int error) {
    reent->_errno = error;
    return -1;
}

static bool write_path(const char *path) {
    // All preparation output is contained below the Games/Switch1 folder.
    return !strncmp(path, "/Games/Switch1/", 15) && path[15];
}

typedef struct {
    FIL file;
    WORD date, time;
} UsbDevFile;

static int device_open(struct _reent *reent, void *handle, const char *path, int flags, int mode) {
    (void)mode;
    path = device_path(path);
    if (!path) return device_errno(reent, EINVAL);
    if ((flags & (O_ACCMODE | O_CREAT | O_TRUNC)) && !write_path(path)) return device_errno(reent, EROFS);
    BYTE access = (flags & O_ACCMODE) != O_WRONLY ? FA_READ : 0;
    if ((flags & O_ACCMODE) != O_RDONLY) access |= FA_WRITE;
    if ((flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL)) access |= FA_CREATE_NEW;
    else if (flags & O_TRUNC) access |= FA_CREATE_ALWAYS;
    else if (flags & O_CREAT) access |= FA_OPEN_ALWAYS;
    UsbDevFile *file = handle;
    mutexLock(&volume_lock);
    FRESULT result = f_open(&file->file, path, access);
    if (result == FR_OK) {
        FILINFO info;
        // FatFs stores timestamps in the directory entry, outside FIL.
        // ExeFS verification compares lstat with fstat before and after hashing.
        result = f_stat(path, &info);
        if (result == FR_OK) {
            file->date = info.fdate;
            file->time = info.ftime;
            if (flags & O_APPEND) result = f_lseek(&file->file, f_size(&file->file));
        }
        if (result != FR_OK) f_close(&file->file);
    }
    mutexUnlock(&volume_lock);
    return result == FR_OK ? 0 : device_errno(reent, fat_error(result));
}

static int device_close(struct _reent *reent, void *handle) {
    UsbDevFile *file = handle;
    mutexLock(&volume_lock);
    FRESULT result = f_close(&file->file);
    mutexUnlock(&volume_lock);
    return result == FR_OK ? 0 : device_errno(reent, fat_error(result));
}

static ssize_t device_read(struct _reent *reent, void *handle, char *out, size_t count) {
    UsbDevFile *file = handle;
    const UINT ask = count > INT_MAX ? INT_MAX : (UINT)count;
    UINT bytes = 0;
    mutexLock(&volume_lock);
    FRESULT result = f_read(&file->file, out, ask, &bytes);
    mutexUnlock(&volume_lock);
    return result == FR_OK ? (ssize_t)bytes : device_errno(reent, fat_error(result));
}

static ssize_t device_write(struct _reent *reent, void *handle, const char *data, size_t count) {
    UsbDevFile *file = handle;
    const UINT ask = count > INT_MAX ? INT_MAX : (UINT)count;
    UINT bytes = 0;
    mutexLock(&volume_lock);
    FRESULT result = f_write(&file->file, data, ask, &bytes);
    mutexUnlock(&volume_lock);
    if (result != FR_OK) return device_errno(reent, fat_error(result));
    return bytes || !ask ? (ssize_t)bytes : device_errno(reent, ENOSPC);
}

static off_t device_seek(struct _reent *reent, void *handle, off_t offset, int mode) {
    UsbDevFile *opened = handle;
    FIL *file = &opened->file;
    mutexLock(&volume_lock);
    const uint64_t base = mode == SEEK_CUR ? f_tell(file) : mode == SEEK_END ? f_size(file) : 0;
    int error = EINVAL;
    uint64_t next = 0;
    if ((mode == SEEK_SET || mode == SEEK_CUR || mode == SEEK_END) && base <= INT64_MAX &&
        offset >= -(int64_t)base && offset <= INT64_MAX - (int64_t)base) {
        next = (uint64_t)((int64_t)base + offset);
        FRESULT result = f_lseek(file, (FSIZE_t)next);
        error = result != FR_OK ? fat_error(result) : f_tell(file) != next ? EINVAL : 0;
    }
    mutexUnlock(&volume_lock);
    return error ? device_errno(reent, error) : (off_t)next;
}

static void device_fill_stat(struct stat *st, bool directory, uint64_t bytes, WORD date, WORD time) {
    memset(st, 0, sizeof *st);
    st->st_mode = directory ? S_IFDIR | 0755 : S_IFREG | 0644;
    st->st_nlink = 1;
    st->st_size = directory ? 0 : (off_t)bytes;
    if (date) {
        struct tm stamp = {.tm_year = (date >> 9) + 80, .tm_mon = ((date >> 5) & 15) - 1,
                           .tm_mday = date & 31, .tm_hour = time >> 11,
                           .tm_min = (time >> 5) & 63, .tm_sec = 2 * (time & 31)};
        st->st_mtime = mktime(&stamp);
    }
}

static int device_fstat(struct _reent *reent, void *handle, struct stat *st) {
    (void)reent;
    UsbDevFile *file = handle;
    mutexLock(&volume_lock);
    const uint64_t size = f_size(&file->file);
    mutexUnlock(&volume_lock);
    device_fill_stat(st, false, size, file->date, file->time);
    return 0;
}

static int device_stat(struct _reent *reent, const char *path, struct stat *st) {
    path = device_path(path);
    if (!path) return device_errno(reent, EINVAL);
    if (!strcmp(path, "/")) {
        device_fill_stat(st, true, 0, 0, 0);
        return 0;
    }
    FILINFO info;
    mutexLock(&volume_lock);
    FRESULT result = f_stat(path, &info);
    mutexUnlock(&volume_lock);
    if (result != FR_OK) return device_errno(reent, fat_error(result));
    device_fill_stat(st, (info.fattrib & AM_DIR) != 0, info.fsize, info.fdate, info.ftime);
    return 0;
}

static int device_sync(struct _reent *reent, void *handle) {
    UsbDevFile *file = handle;
    mutexLock(&volume_lock);
    FRESULT result = f_sync(&file->file);
    mutexUnlock(&volume_lock);
    return result == FR_OK ? 0 : device_errno(reent, fat_error(result));
}

static int device_mkdir(struct _reent *reent, const char *path, int mode) {
    (void)mode;
    path = device_path(path);
    if (!path || (!write_path(path) && strcmp(path, "/Games") && strcmp(path, "/Games/Switch1")))
        return device_errno(reent, EACCES);
    mutexLock(&volume_lock);
    FRESULT result = f_mkdir(path);
    mutexUnlock(&volume_lock);
    return result == FR_OK ? 0 : device_errno(reent, fat_error(result));
}

static int device_unlink(struct _reent *reent, const char *path) {
    path = device_path(path);
    if (!path || !write_path(path)) return device_errno(reent, EACCES);
    mutexLock(&volume_lock);
    FRESULT result = f_unlink(path);
    mutexUnlock(&volume_lock);
    return result == FR_OK ? 0 : device_errno(reent, fat_error(result));
}

static int device_rename(struct _reent *reent, const char *old_path, const char *new_path) {
    old_path = device_path(old_path);
    new_path = device_path(new_path);
    if (!old_path || !new_path || !write_path(old_path) || !write_path(new_path)) return device_errno(reent, EACCES);
    mutexLock(&volume_lock);
    FRESULT result = f_rename(old_path, new_path);
    mutexUnlock(&volume_lock);
    return result == FR_OK ? 0 : device_errno(reent, fat_error(result));
}

typedef struct { DIR directory; } UsbDevDirectory;
static DIR_ITER *device_diropen(struct _reent *reent, DIR_ITER *iter, const char *path) {
    path = device_path(path);
    if (!path) {
        device_errno(reent, EINVAL);
        return NULL;
    }
    UsbDevDirectory *dir = iter->dirStruct;
    mutexLock(&volume_lock);
    FRESULT result = f_opendir(&dir->directory, path);
    mutexUnlock(&volume_lock);
    if (result == FR_OK) return iter;
    device_errno(reent, fat_error(result));
    return NULL;
}

static int device_dirnext(struct _reent *reent, DIR_ITER *iter, char *name, struct stat *st) {
    UsbDevDirectory *dir = iter->dirStruct;
    FILINFO info;
    FRESULT result;
    mutexLock(&volume_lock);
    do {
        result = f_readdir(&dir->directory, &info);
    } while (result == FR_OK && info.fname[0] && strlen(info.fname) > NAME_MAX);
    mutexUnlock(&volume_lock);
    if (result != FR_OK) return device_errno(reent, fat_error(result));
    if (!info.fname[0]) return device_errno(reent, ENOENT);
    strcpy(name, info.fname);
    device_fill_stat(st, (info.fattrib & AM_DIR) != 0, info.fsize, info.fdate, info.ftime);
    return 0;
}

static int device_dirclose(struct _reent *reent, DIR_ITER *iter) {
    UsbDevDirectory *dir = iter->dirStruct;
    mutexLock(&volume_lock);
    FRESULT result = f_closedir(&dir->directory);
    mutexUnlock(&volume_lock);
    return result == FR_OK ? 0 : device_errno(reent, fat_error(result));
}

static int device_statvfs(struct _reent *reent, const char *path, struct statvfs *st) {
    if (!device_path(path)) return device_errno(reent, EINVAL);
    FATFS *fs = NULL;
    DWORD clusters = 0;
    mutexLock(&volume_lock);
    FRESULT result = f_getfree("/", &clusters, &fs);
    if (result == FR_OK) {
        memset(st, 0, sizeof *st);
        st->f_bsize = st->f_frsize = (unsigned long)fs->csize * fs->ssize;
        st->f_blocks = fs->n_fatent - 2;
        st->f_bfree = st->f_bavail = clusters;
        st->f_namemax = NAME_MAX;
    }
    mutexUnlock(&volume_lock);
    return result == FR_OK ? 0 : device_errno(reent, fat_error(result));
}

static const devoptab_t usb_device = {
    .name = IZ_USB_PREPARED_DEVICE, .structSize = sizeof(UsbDevFile), .dirStateSize = sizeof(UsbDevDirectory),
    .open_r = device_open, .close_r = device_close, .read_r = device_read, .write_r = device_write,
    .seek_r = device_seek, .fstat_r = device_fstat, .stat_r = device_stat, .lstat_r = device_stat,
    .unlink_r = device_unlink, .rmdir_r = device_unlink, .mkdir_r = device_mkdir, .rename_r = device_rename,
    .diropen_r = device_diropen, .dirnext_r = device_dirnext, .dirclose_r = device_dirclose,
    .statvfs_r = device_statvfs, .fsync_r = device_sync,
};

static int mount_device(IzExternalSource *source, bool (*cancel)(void *), void *ctx, bool writable) {
    const int result = open_volume(source, cancel, ctx, writable);
    if (result) return result;
    if (AddDevice(&usb_device) >= 0) return 0;
    iz_usb_source_close(source);
    return EIO;
}

int iz_usb_preparation_open(IzExternalSource *source) {
    return mount_device(source, NULL, NULL, true);
}

int iz_usb_preparation_read_only(IzExternalSource *source, bool (*cancel)(void *), void *ctx) {
    return mount_device(source, cancel, ctx, false);
}

int iz_usb_preparation_close(IzExternalSource *source) {
    RemoveDevice(IZ_USB_PREPARED_DEVICE ":");
    return iz_usb_source_close(source);
}

bool iz_usb_preparation_commit(void) {
    mutexLock(&volume_lock);
    bool ok = active && disk_ioctl(0, CTRL_SYNC, NULL) == RES_OK;
    mutexUnlock(&volume_lock);
    return ok;
}
