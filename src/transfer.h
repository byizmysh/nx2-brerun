#ifndef IZ_TRANSFER_H
#define IZ_TRANSFER_H

#include <stdbool.h>
#include "br_mtp.h"
#include <stddef.h>
#include <stdatomic.h>
#include <stdint.h>

enum { IZ_TRANSFER_PORT = 38617, IZ_TRANSFER_NAME_CAP = 201, IZ_TRANSFER_CODE_DIGITS = 4,
       IZ_TRANSFER_QUEUE_CAP = 64 };

typedef enum {
    IZ_TRANSFER_READY, IZ_TRANSFER_RECEIVING, IZ_TRANSFER_DONE, IZ_TRANSFER_SPLIT,
    IZ_TRANSFER_INTERRUPTED, IZ_TRANSFER_INVALID, IZ_TRANSFER_EXISTS, IZ_TRANSFER_NO_SPACE,
    IZ_TRANSFER_DISK_ERROR, IZ_TRANSFER_LOCKED, IZ_TRANSFER_NETWORK_ERROR, IZ_TRANSFER_RESUME_ERROR,
    IZ_TRANSFER_CANCELLED, IZ_TRANSFER_FILE_LIMIT, IZ_TRANSFER_INSTALLING,
    IZ_TRANSFER_INSTALLED, IZ_TRANSFER_INSTALL_ERROR, IZ_TRANSFER_READ_ERROR
} IzTransferStatus;

typedef enum { IZ_QUEUE_WAITING, IZ_QUEUE_RECEIVING, IZ_QUEUE_SAVED, IZ_QUEUE_PAUSED,
               IZ_QUEUE_FAILED, IZ_QUEUE_CANCELLED, IZ_QUEUE_INSTALLING, IZ_QUEUE_INSTALLED } IzTransferQueueState;
typedef struct {
    char name[IZ_TRANSFER_NAME_CAP];
    uint64_t size;
    IzTransferQueueState state;
    IzTransferStatus result;
} IzTransferQueueItem;
typedef struct {
    unsigned count;
    IzTransferQueueItem items[IZ_TRANSFER_QUEUE_CAP];
} IzTransferQueue;

typedef struct {
    unsigned files;
    uint64_t bytes;
} IzTransferTotals;

typedef enum { IZ_TRANSFER_PAUSE = 1, IZ_TRANSFER_CANCEL, IZ_TRANSFER_NEXT } IzTransferCommand;

typedef enum { BR_RX_HTTP, BR_RX_GAMES, BR_RX_MODS, BR_RX_IPS, BR_RX_SAVE, BR_RX_ART } BrReceive;

typedef struct {
    BrReceive usb;
    uint64_t usb_nonce;
    BrMtpRead usb_read;
    void *usb_source;
    atomic_bool usb_ended;
    atomic_uchar usb_note[128];
    bool (*accept_file)(void *,const char *,char *,size_t);
    const char *directory;
    bool mods; // Same receiver and protocol; only the accepted files and destination differ.
    char destination[128];
    const unsigned char *logo;
    size_t logo_size;
    // Runs on the receiver thread only after publication of a complete archive.
    bool (*install_mod)(void *, const char *, char *, size_t);
    void *install_context;
    atomic_uchar install_message[256];
    int listener;
    uint64_t part_size;
    char code[IZ_TRANSFER_CODE_DIGITS + 1];
    unsigned attempts;
    atomic_bool stop;
    atomic_uint limit_mib;
    atomic_int status;
    _Atomic uint64_t received, total;
    atomic_uint pending, completed;
    _Atomic uint64_t completed_bytes[2];
    atomic_uint job, command;
    atomic_uchar filename[IZ_TRANSFER_NAME_CAP];
    _Atomic uint64_t bytes_per_second, seconds_left, rate_updated_ms;
    // Only the server writes the draft. Readers use a versioned atomic copy.
    IzTransferQueue queue_draft;
    atomic_uint queue_revision;
    atomic_uchar queue_bytes[sizeof(IzTransferQueue)];
} IzTransfer;

// The single receiver publishes the byte sum in the next slot before advancing
// the file count. A paused writer always leaves the previous pair readable.
static inline IzTransferTotals iz_transfer_totals(const IzTransfer *transfer) {
    IzTransferTotals totals;
    do {
        totals.files = atomic_load(&transfer->completed);
        totals.bytes = atomic_load(&transfer->completed_bytes[totals.files & 1]);
    } while (totals.files != atomic_load(&transfer->completed));
    return totals;
}

bool iz_transfer_open(IzTransfer *, const char *directory, uint32_t address, uint16_t port,
                      unsigned split_mib, uint64_t random);
bool iz_transfer_open_mods(IzTransfer *, const char *directory, const char *game,
                           uint32_t address, uint16_t port, uint64_t random);
bool br_transfer_usb_open(IzTransfer *,BrReceive,const char *,unsigned,uint64_t);
void br_transfer_usb_run(void *);
void iz_transfer_run(void *);
void iz_transfer_close(IzTransfer *);
void iz_transfer_filename(const IzTransfer *, char name[IZ_TRANSFER_NAME_CAP]);
void iz_transfer_install_message(const IzTransfer *, char message[256]);
void iz_transfer_request(IzTransfer *, unsigned job, IzTransferCommand command);
bool iz_transfer_queue(const IzTransfer *, IzTransferQueue *out, unsigned *revision);

#endif
