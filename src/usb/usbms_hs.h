/* SPDX-License-Identifier: GPL-2.0-or-later
 * usbms's usb:hs transport (usbms_hs.c). Internal. */
#pragma once

#include <switch.h>
#include "usbms.h"

#define HS_PAGE 0x1000u
#define HS_MAX_URB 4u
#define HS_OUT_BYTES 0x10000u
#define HS_CBW_LEN 31u
#define HS_CSW_LEN 13u

typedef struct {
    u32 id;
    u16 vid, pid;
    u8 speed;
    u8 in_addr, out_addr;
    u16 in_mps, out_mps;
} HsDrive;

/* Partition size and format already determined at mount time. */
const char *usbms_volume_info(u64 *bytes);

/* Read-only volume access while the source holds the volume lock. */
int usbms_read_volume(u64 offset, u8 *out, u32 size);

void hs_set_log(UsbmsLog log);
void hs_logf(const char* format, ...) __attribute__((format(printf, 1, 2)));

/* The session and its client object; sets the worker deadline for an offered drive. */
int hs_open(UsbmsOpenService open_service, u32 wait_ms);
/* Takes the offered drive's interface (-2: none is offered); the IN buffer holds in_data bytes of
 * data then a page for the CSW. */
int hs_attach(u32 in_data, HsDrive* drive, bool (*cancelled)(void));
/* Sends size bytes (at most HS_OUT_BYTES) on the OUT endpoint. */
int hs_send(const void* data, u32 size);
/* Receives urbs URBs of urb_size bytes into the IN buffer from offset 0;
 * *got is the bytes moved. The data stays in hs_in_data(). */
int hs_receive(u32 urb_size, u32 urbs, u32* got);
/* Receives the 13-byte CSW into csw. */
int hs_receive_csw(u8* csw);
const u8* hs_in_data(void);
void hs_detach(void);
void hs_close(void);
/* After close, an unacknowledged transfer pins its buffers for this process. */
bool hs_needs_restart(void);
/* 1 when the state event fired since the last look (never waits). */
int hs_changed(void);

/* Report a settled insertion (1) or removal (2). Never acquires an interface. */
int hs_watch_drive(bool first);
