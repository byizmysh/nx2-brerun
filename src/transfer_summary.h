// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "transfer.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

typedef struct {
    unsigned done, failed, paused, active;
    uint64_t bytes, total, eta;
} BrQueueSummary;

// Only throttle incremental progress. File, queue and error transitions bypass this.
static inline bool br_progress_due(bool visible, uint64_t elapsed_ms, uint64_t previous,
                                   uint64_t received, uint64_t total, bool speed_changed) {
    if (total && received == total && previous != received) return true;
    if (visible) return elapsed_ms >= 125 && (received != previous || speed_changed);
    // The library only shows whole percentages. Transfer sizes are bounded by NUP_PART_LIMIT.
    return elapsed_ms >= 500 && total && received * 100 / total != previous * 100 / total;
}

// The receiver is serial. Estimate remaining upload time at the measured
// wire rate, without pretending to predict SD verification or mod installation.
static inline BrQueueSummary br_queue_summary(const IzTransferQueue *queue, uint64_t received, uint64_t rate) {
    BrQueueSummary out = {.eta = UINT64_MAX};
    for (unsigned i = 0; i < queue->count; ++i) {
        const IzTransferQueueItem *item = &queue->items[i];
        out.total += item->size; // At most 64 files of 100 x 4000 MiB.
        switch (item->state) {
            case IZ_QUEUE_INSTALLED: case IZ_QUEUE_SAVED:
                ++out.done;
                out.bytes += item->size;
                break;
            case IZ_QUEUE_RECEIVING:
                out.active = i + 1;
                out.bytes += received < item->size ? received : item->size;
                break;
            case IZ_QUEUE_INSTALLING: out.bytes += item->size; break;
            case IZ_QUEUE_PAUSED: ++out.paused; break;
            case IZ_QUEUE_CANCELLED: case IZ_QUEUE_FAILED:
                ++out.failed;
                if (item->result == IZ_TRANSFER_INSTALL_ERROR) out.bytes += item->size;
                break;
            default: break;
        }
    }
    if (rate && out.active && !out.failed && !out.paused && out.total > out.bytes)
        out.eta = 1 + (out.total - out.bytes - 1) / rate;
    return out;
}

static inline const char *br_queue_label(const IzTransferQueueItem *item) {
    switch (item->state) {
        case IZ_QUEUE_RECEIVING: return "Receiving";
        case IZ_QUEUE_SAVED: return item->result == IZ_TRANSFER_SPLIT ? "Saved in parts" : "Saved";
        case IZ_QUEUE_PAUSED: return "Paused";
        case IZ_QUEUE_CANCELLED: return "Cancelled";
        case IZ_QUEUE_INSTALLING: return "Installing…";
        case IZ_QUEUE_INSTALLED: return "Installed";
        case IZ_QUEUE_FAILED:
            switch (item->result) {
                case IZ_TRANSFER_EXISTS: return "Already exists";
                case IZ_TRANSFER_NO_SPACE: return "SD card full";
                case IZ_TRANSFER_FILE_LIMIT: return "File too large";
                case IZ_TRANSFER_INVALID: return "Invalid file";
                case IZ_TRANSFER_READ_ERROR: return "Read failed";
                case IZ_TRANSFER_DISK_ERROR: return "Write failed";
                case IZ_TRANSFER_RESUME_ERROR: return "Resume failed";
                case IZ_TRANSFER_INSTALL_ERROR: return "Install failed";
                default: return "Failed";
            }
        default: return "Waiting";
    }
}

// Only offer a read-only check of the displayed, published game. Split
// NUP transfers are saved as <stem>/001, <stem>/002 and so on.
static inline bool br_received_nup(const IzTransferQueue *queue, const char *name, char path[512]) {
    size_t n = strlen(name);
    if (n <= 4 || n >= IZ_TRANSFER_NAME_CAP || name[0] == '.' || name[0] == ' ' ||
        strpbrk(name, "/\\:") || strcasecmp(name+n-4, ".nup")) return false;
    bool found = false;
    for (unsigned i = 0; i < queue->count; i++) {
        const IzTransferQueueItem *item = &queue->items[i];
        if (item->state == IZ_QUEUE_RECEIVING || item->state == IZ_QUEUE_INSTALLING ||
            item->state == IZ_QUEUE_WAITING) return false;
        if (strcmp(item->name,name)) continue;
        // Retries with different sizes occupy separate rows. A name alone
        // cannot tell which of two matching jobs is currently displayed.
        if (found || item->state != IZ_QUEUE_SAVED) return false;
        if (item->result == IZ_TRANSFER_SPLIT) {
            size_t stem = n-4;
            while (stem && (name[stem-1] == ' ' || name[stem-1] == '.')) --stem;
            if (!stem) return false;
            snprintf(path, 512, "sdmc:/Games/%.*s/001", (int)stem, name);
        } else if (item->result == IZ_TRANSFER_DONE)
            snprintf(path, 512, "sdmc:/Games/%s", name);
        else return false;
        found = true;
    }
    return found;
}

// USB receipts last for one session. A failed object has no resume checkpoint.
static inline const char *br_usb_hint(BrReceive kind,bool ended) {
    if (ended) return "Reopen USB-C and send unfinished files again from the start.";
    switch (kind) {
        case BR_RX_GAMES: return "64 files per session. FAT32 games split into up to 100 parts of 4,000 MiB.";
        case BR_RX_IPS: return "64 files per session. IPS and IPS32 up to 16 MiB. PCHTXT up to 512 KiB.";
        case BR_RX_SAVE: return "64 files per session. Each BreRun backup ZIP must be smaller than 4 GiB.";
        case BR_RX_ART: return "64 files per session. JPG and PNG up to 1 MiB each.";
        default: return "64 files per session. Interrupted USB uploads must be sent again.";
    }
}
