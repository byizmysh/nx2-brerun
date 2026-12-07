/* SPDX-License-Identifier: GPL-2.0-or-later
 * usbms: access to a USB drive from a
 * Switch 2 homebrew process (an NRO, or HEN itself), through usb:hs.
 *
 * Layers: usbms_hs.c talks to usb:hs (the Switch 2 form of the service:
 * a domain session, an interface filter for SCSI bulk-only mass storage,
 * endpoints whose data buffer is bound once and whose completions come
 * back in a report ring in transfer memory); usbms.c speaks SCSI over
 * Bulk-Only Transport (INQUIRY, TEST UNIT READY, REQUEST SENSE,
 * READ CAPACITY(10), READ(10), and WRITE(10) only for an explicitly
 * writable mount), finds the partition (whole disk, MBR or GPT) and mounts
 * FAT/exFAT with FatFs.
 *
 * Every function takes one lock: callers may use it from several threads.
 */
#pragma once

#include <switch.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Callback to open this process's normal usb:hs session. */
typedef Result (*UsbmsOpenService)(Service* out);
/* One line of log text, without a newline. */
typedef void (*UsbmsLog)(const char* line);

typedef struct {
    u16 vid, pid;
    u8 speed;               /* the profile's speed byte, as usb:hs reports it */
    u16 in_max_packet;      /* bulk IN wMaxPacketSize: 512 high speed, 1024 SuperSpeed */
    u32 block_size;         /* the drive's logical block size */
    u32 block_count;        /* blocks (READ CAPACITY(10): at most 2 TiB usable) */
    u32 partition_lba;      /* where the mounted volume starts */
    u8 fs_type;             /* FatFs FS_FAT12/16/32/EXFAT, 0 when not mounted */
    u32 urb_size, urbs;     /* the data phase of one READ(10): urbs x urb_size */
    char vendor[9], product[17];
    u64 bytes_read;         /* totals since attach */
    u64 commands;
} UsbmsInfo;

/* Opens usb:hs and sets the maximum wait for an offered drive during attach. */
int usbms_open(UsbmsOpenService open_service, UsbmsLog log, u32 wait_ms);

/* Takes a bulk-only mass-storage interface and reads its capacity. */
int usbms_attach(u32 urb_size, u32 urbs);
int usbms_attach_cancellable(u32 urb_size, u32 urbs, bool (*cancel)(void*), void* user);
bool usbms_cancel_observed(void);
/* -2 from usbms_attach: no drive is offered. */
#define USBMS_NO_DRIVE (-2)

/* Finds the partition and mounts it, read-only. */
int usbms_mount(void);
int usbms_mount_mode(bool writable);

/* Releases everything (interface, session). */
void usbms_close(void);

#ifdef __cplusplus
}
#endif
