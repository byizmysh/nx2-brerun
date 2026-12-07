// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdbool.h>
#include "layered/bridge.h"

bool iz_usb_prepare_candidate(const char *name);
int iz_usb_prepare_switch(const char *folder, const char *name, const char *self,
                          const char *confirmed, bool (*cancel)(void *),
                          void (*progress)(void *, const IzLayeredProgress *), void *ctx,
                          IzLayeredProgress *result);

bool iz_usb_unfinished_name(const char *folder, const char *name);
int iz_usb_remove_unfinished(const char *folder, const char *name, bool (*cancel)(void *), void *ctx);
