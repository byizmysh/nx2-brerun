// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../install_layout.h"

// Recovery stays visible after switching between kaiHEN and IZ2S profiles.
#define IZ_LFS_JOURNAL KAIHEN_APP_ROOT "/.layered"
#define IZ_LFS_RESTORE_LOG KAIHEN_APP_ROOT "/layered-restore.txt"
#define IZ_LFS_FILE_RETURN KAIHEN_APP_ROOT "/.brerun-file-return"
#define IZ_LFS_SPLIT_RECORD KAIHEN_APP_ROOT "/.brerun-romfs-parts"
#define IZ_LFS_HEADER "nx2-brerun layered 1"
#define IZ_LFS_PATCH_ROOT "sdmc:/kaihen/exefs_patches/" IZ_INSTALL_FOLDER
// Read-only interlock. Another launcher may still own kaihen/contents and donor saves.
// Never pass this path to the BreRun journal reader, writer or recovery code.
#define IZ_EXTERNAL_LFS_PATH "/nx2-flow/.layered"
#define IZ_EXTERNAL_LFS_LOCK "sdmc:" IZ_EXTERNAL_LFS_PATH
#define IZ_EXTERNAL_LFS_WHERE "   /   SD:" IZ_EXTERNAL_LFS_PATH
// More than one application uses this path. Its name cannot identify the writer.
#define IZ_EXTERNAL_LFS_NOTICE "Close the game. Reopen the launcher that last used the donor." IZ_EXTERNAL_LFS_WHERE
#define IZ_MULTIPLE_LFS_NOTICE "Two recovery records. Keep the donor closed and check both launchers." IZ_EXTERNAL_LFS_WHERE
#define IZ_EXTERNAL_LFS_BUSY (-2)
#ifdef IZ_BRERUN_TEST_INSTALL
#define IZ_OTHER_LFS_ROOT "sdmc:/switch/nx2-brerun"
#else
#define IZ_OTHER_LFS_ROOT "sdmc:/switch/nx2-brerun-test"
#endif
#define IZ_OTHER_LFS_RECORDS IZ_OTHER_LFS_ROOT "/.layered", IZ_OTHER_LFS_ROOT "/.layered.previous", \
    IZ_OTHER_LFS_ROOT "/.brerun-file-return", IZ_OTHER_LFS_ROOT "/.layered-language", IZ_OTHER_LFS_ROOT "/.brerun-romfs-parts"
#define IZ_LFS_RECORDS IZ_LFS_JOURNAL, IZ_LFS_JOURNAL ".previous", IZ_LFS_FILE_RETURN, IZ_LFS_SPLIT_RECORD, \
    "sdmc:/nx2/.layered", "sdmc:/nx2-relink/.layered", IZ_OTHER_LFS_RECORDS, IZ_EXTERNAL_LFS_LOCK
