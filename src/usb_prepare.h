// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdbool.h>
#include <string.h>
#include "layered/bridge.h"

#define IZ_USB_STAGE_SPACE "Checking free space on the USB drive"
#define IZ_USB_STAGE_READ "Reading RomFS from USB"
#define IZ_USB_STAGE_UNPACK "Decompressing RomFS"
#define IZ_USB_STAGE_WRITE "Writing RomFS to USB"
#define IZ_USB_STAGE_FLUSH "Waiting for USB to save the written data"
#define IZ_USB_STAGE_VERIFY "Checking the original archive"
#define IZ_USB_STAGE_COMMIT "Saving the prepared game"
#define IZ_USB_STAGE_SD_SPACE "Checking free space on microSD"
#define IZ_USB_STAGE_SD_EXEFS "Copying ExeFS to microSD"
#define IZ_USB_STAGE_SD_WRITE "Writing RomFS to microSD"
#define IZ_USB_STAGE_SD_FLUSH "Saving the written data to microSD"
#define IZ_USB_STAGE_SD_VERIFY "Verifying the copy on microSD"
#define IZ_USB_SD_LIBRARY "Games/Switch1/USB Imports"

static inline bool iz_usb_sd_romfs_path(const char *relative) {
    return !strncmp(relative, IZ_USB_SD_LIBRARY "/", sizeof(IZ_USB_SD_LIBRARY));
}

bool iz_usb_prepare_candidate(const char *name);
int iz_usb_prepare_switch(const char *folder, const char *name, const char *self,
                          const char *confirmed, bool (*cancel)(void *),
                          void (*progress)(void *, const IzLayeredProgress *), void *ctx,
                          IzLayeredProgress *result, char installed[512]);
int iz_usb_install_romfs(const IzExternalGame *game, bool (*cancel)(void *),
                         void (*progress)(void *, const IzLayeredProgress *), void *ctx,
                         IzLayeredProgress *result, char installed[512]);

bool iz_usb_unfinished_name(const char *folder, const char *name);
int iz_usb_remove_unfinished(const char *folder, const char *name, bool (*cancel)(void *), void *ctx);
