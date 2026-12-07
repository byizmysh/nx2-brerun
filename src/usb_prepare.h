// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdbool.h>
#include "layered/bridge.h"

#define IZ_USB_STAGE_SPACE "Checking free space on the USB drive"
#define IZ_USB_STAGE_READ "Reading RomFS from USB"
#define IZ_USB_STAGE_UNPACK "Decompressing RomFS"
#define IZ_USB_STAGE_WRITE "Writing RomFS to USB"
#define IZ_USB_STAGE_FLUSH "Waiting for USB to save the written data"
#define IZ_USB_STAGE_VERIFY "Checking the original archive"
#define IZ_USB_STAGE_COMMIT "Saving the prepared game"

bool iz_usb_prepare_candidate(const char *name);
int iz_usb_prepare_switch(const char *folder, const char *name, const char *self,
                          const char *confirmed, bool (*cancel)(void *),
                          void (*progress)(void *, const IzLayeredProgress *), void *ctx,
                          IzLayeredProgress *result, IzExternalGame *ready_game);

bool iz_usb_unfinished_name(const char *folder, const char *name);
int iz_usb_remove_unfinished(const char *folder, const char *name, bool (*cancel)(void *), void *ctx);
