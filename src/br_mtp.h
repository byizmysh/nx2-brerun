// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>

typedef enum { BR_MTP_OK, BR_MTP_INVALID, BR_MTP_EXISTS, BR_MTP_FULL, BR_MTP_ERROR } BrMtpResult;
// Returns bytes read, zero at the declared end, or -1 on failure.
typedef int (*BrMtpRead)(void *source, void *buf, size_t capacity);
// read == NULL is a preflight only. A successful data call must consume the
// complete file, validate it, and publish before returning BR_MTP_OK.
typedef BrMtpResult (*BrMtpAccept)(void *ctx,const char *name,uint64_t size,
                                    BrMtpRead read,void *source);
typedef void (*BrMtpNote)(void *ctx,const char *message);
// Blocks on the receiver thread until stopped or unplugged. directory is a
// short ASCII label, never a path. No SD files are exposed through this API.
bool br_mtp_run(void *ctx,const char *directory,const atomic_bool *stop,
                BrMtpAccept accept,BrMtpNote note);

// Read-only session for a caller-prepared ZIP. The computer only sees name,
// never the local path. As with reception, true means a clean local stop.
bool br_mtp_share(void *ctx,const char *path,const char *name,const atomic_bool *stop,BrMtpNote note);

// Main-thread opt-in presence check. It owns usb:ds until closed and has
// no bulk endpoints, MTP protocol, storage, or file callbacks.
typedef enum { BR_USB_UNAVAILABLE, BR_USB_DETACHED, BR_USB_UNKNOWN, BR_USB_HOST } BrUsbLink;
BrUsbLink br_usb_link_poll(void);
void br_usb_link_close(void);
