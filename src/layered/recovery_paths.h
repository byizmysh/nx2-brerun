// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../install_layout.h"

// Recovery stays visible after switching between kaiHEN and IZ2S profiles.
#define IZ_LFS_JOURNAL KAIHEN_APP_ROOT "/.layered"
#define IZ_LFS_RESTORE_LOG KAIHEN_APP_ROOT "/layered-restore.txt"
#define IZ_LFS_FILE_RETURN KAIHEN_APP_ROOT "/.brerun-file-return"
#define IZ_LFS_SPLIT_RECORD KAIHEN_APP_ROOT "/.brerun-romfs-parts"
#define IZ_PRIOR_LFS_JOURNAL "sdmc:/nx2-flow/.layered"
#define IZ_PRIOR_FILE_RETURN "sdmc:/nx2-flow/.brerun-file-return"
#ifdef IZ_BRERUN_TEST_INSTALL
#define IZ_OTHER_LFS_ROOT "sdmc:/switch/nx2-brerun"
#else
#define IZ_OTHER_LFS_ROOT "sdmc:/switch/nx2-brerun-test"
#endif
#define IZ_OTHER_LFS_RECORDS IZ_OTHER_LFS_ROOT "/.layered", IZ_OTHER_LFS_ROOT "/.layered.previous", \
    IZ_OTHER_LFS_ROOT "/.brerun-file-return", IZ_OTHER_LFS_ROOT "/.layered-language", IZ_OTHER_LFS_ROOT "/.brerun-romfs-parts"
#define IZ_LFS_RECORDS IZ_LFS_JOURNAL, IZ_LFS_JOURNAL ".previous", IZ_LFS_FILE_RETURN, IZ_LFS_SPLIT_RECORD, \
    IZ_PRIOR_LFS_JOURNAL, IZ_PRIOR_LFS_JOURNAL ".previous", IZ_PRIOR_FILE_RETURN, \
    "sdmc:/nx2/.layered", "sdmc:/nx2-relink/.layered", IZ_OTHER_LFS_RECORDS
