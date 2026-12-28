// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "external_source.h"

#ifdef __cplusplus
extern "C" {
#endif

// Call from a worker. Open acquires a read-only FAT/exFAT volume through
// the process's own usb:hs session. It returns 0 or a positive errno.
int iz_usb_source_open(IzExternalSource *out);
int iz_usb_source_open_cancellable(IzExternalSource *out, bool (*cancel)(void *), void *ctx);
int iz_usb_source_close(IzExternalSource *source);
// Worker only. Uses the most recent mount and file index, with no device I/O.
void iz_usb_volume_label(char *out, size_t capacity);
#define IZ_USB_PREPARED_DEVICE "brusb"
#define IZ_USB_PREPARED_PREFIX IZ_USB_PREPARED_DEVICE ":/"
// Exclusive writable mount for preparation. The worker must close every
// file and join the extractor before releasing the mount.
int iz_usb_preparation_open(IzExternalSource *source);
int iz_usb_preparation_read_only(IzExternalSource *source, bool (*cancel)(void *), void *ctx);
int iz_usb_preparation_close(IzExternalSource *source);
bool iz_usb_preparation_commit(void);
// Enumerate one FAT directory on a worker, without scanning or opening games.
int iz_usb_list_directory(const char *path, IzExternalVisit visit, bool (*cancel)(void *), void *ctx);
// Idle USB source screen only. Returns 1 on insertion, 2 on removal, 0 if unchanged,
// or -1 if event monitoring is unavailable. Initial observation never waits.
int iz_usb_watch_drive(bool first);
void iz_usb_watch_close(void);

#ifdef __cplusplus
}
#endif
