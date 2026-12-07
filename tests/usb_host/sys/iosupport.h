// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

struct _reent { int _errno; };
typedef struct { void *dirStruct; } DIR_ITER;
typedef struct {
    const char *name;
    size_t structSize, dirStateSize;
    int (*open_r)(struct _reent *, void *, const char *, int, int);
    int (*close_r)(struct _reent *, void *);
    ssize_t (*read_r)(struct _reent *, void *, char *, size_t);
    ssize_t (*write_r)(struct _reent *, void *, const char *, size_t);
    off_t (*seek_r)(struct _reent *, void *, off_t, int);
    int (*fstat_r)(struct _reent *, void *, struct stat *);
    int (*stat_r)(struct _reent *, const char *, struct stat *);
    int (*lstat_r)(struct _reent *, const char *, struct stat *);
    int (*unlink_r)(struct _reent *, const char *);
    int (*rmdir_r)(struct _reent *, const char *);
    int (*mkdir_r)(struct _reent *, const char *, int);
    int (*rename_r)(struct _reent *, const char *, const char *);
    DIR_ITER *(*diropen_r)(struct _reent *, DIR_ITER *, const char *);
    int (*dirnext_r)(struct _reent *, DIR_ITER *, char *, struct stat *);
    int (*dirclose_r)(struct _reent *, DIR_ITER *);
    int (*statvfs_r)(struct _reent *, const char *, struct statvfs *);
    int (*fsync_r)(struct _reent *, void *);
} devoptab_t;

int AddDevice(const devoptab_t *);
int RemoveDevice(const char *);
