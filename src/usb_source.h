// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "external_source.h"

#ifdef __cplusplus
extern "C" {
#endif

// Call from a worker. Open acquires a read-only FAT/exFAT volume through
// the process's own usb:hs session. It returns 0 or a positive errno.
int iz_usb_source_open(IzExternalSource *out);
void iz_usb_source_close(IzExternalSource *source);
#ifdef __cplusplus
}
#endif
