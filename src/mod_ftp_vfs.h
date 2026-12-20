// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <dirent.h>
#include <stdio.h>
#include <stdbool.h>
enum { IZ_MOD_FTP_PATH = 1024 };
struct FtpVfsFile { FILE *fd; size_t remaining; char transaction[IZ_MOD_FTP_PATH], target[IZ_MOD_FTP_PATH]; };
struct FtpVfsDir { DIR *fd; int synthetic; };
struct FtpVfsDirEntry { struct dirent *entry; };
int ftp_vfs_finish(struct FtpVfsFile *file);
bool iz_mod_ftp_vfs_open(const char *data, const char *atmosphere);
