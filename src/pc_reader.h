// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// One connection per worker. Initialize with IZ_PC_READER_INIT before use.
// On Switch, acquire the shared network owner on the main thread before
// dispatching the worker, then release it on the main thread after it joins.
// Every socket operation has a deadline. Use from a background worker.
#define IZ_PC_READER_INIT {-1, false, 0, NULL, NULL, 0, 0}
enum { IZ_PC_HOST_CAP = 22, IZ_PC_PATH_MAX = 0x300 };
typedef struct {
    int fd;
    bool file_open;
    uint64_t size;
    bool (*cancel)(void *);
    void *user;
    unsigned window, fast_reads; // Per connection, never written to disk.
} IzPcReader;
typedef bool (*IzPcEntry)(const char *name, bool directory, uint64_t size, void *context);
// Return zero or a positive errno value. On a failed OPEN, READ cannot read
// the previous file. Wire/transport failures invalidate the whole connection.
int iz_pc_endpoint(const char *text, char canonical[IZ_PC_HOST_CAP]);
int iz_pc_discover(char host[IZ_PC_HOST_CAP]);
int iz_pc_discover_for_reader(const IzPcReader *, char host[IZ_PC_HOST_CAP]);
int iz_pc_connect(IzPcReader *, const char *host);
void iz_pc_close(IzPcReader *);
int iz_pc_list(IzPcReader *, const char *path, IzPcEntry, void *context);
int iz_pc_open(IzPcReader *, const char *path, uint64_t *size);
int iz_pc_read(IzPcReader *, uint64_t offset, void *out, size_t size);
#ifdef __cplusplus
}
#endif
