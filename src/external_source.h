// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef bool (*IzExternalVisit)(const char *name, bool directory, uint64_t size, void *ctx);
typedef bool (*IzExternalFileFound)(const char *folder, const char *name, uint64_t size, void *ctx);
typedef struct {
    void *ctx;
    int (*list)(void *, const char *, IzExternalVisit, void *);
    int (*read)(void *, const char *, uint64_t expected_size, uint64_t offset, void *, size_t);
} IzExternalSource;
enum { IZ_EXT_PATH = 769 };
typedef struct {
    char folder[IZ_EXT_PATH];
    uint64_t title, image_bytes, npdm_bytes;
    unsigned parts;
    int kind;
    // In-memory fingerprint of at most 16 KiB, set only after preparation.
    bool sampled;
    uint8_t sample[32];
} IzExternalGame;
typedef struct { int kind, aspace; char name[128]; } IzExternalOptions;
typedef enum { IZ_EXT_LINK_UNKNOWN, IZ_EXT_LINK_WIFI, IZ_EXT_LINK_WIRED } IzExternalLink;
typedef struct {
    uint64_t bytes, elapsed_ns;
    double mib_per_sec;
    bool measured;
    IzExternalLink link;
} IzExternalSpeed;
int iz_external_sample(const IzExternalSource *, const IzExternalGame *, bool pc, uint8_t sample[32]);
int iz_external_measure(const IzExternalSource *, const IzExternalGame *, bool pc, IzExternalSpeed *);
bool iz_external_component(const char *name);
int iz_external_title(const IzExternalSource *, const char *folder, uint64_t npdm_bytes, uint64_t *title, int *kind, int *flags);
int iz_external_game_at(const IzExternalSource *, const char *folder, IzExternalGame *);
// Invalid games are skipped. The optional file visitor receives ordinary files
// in the same scan. Discard collected entries on any other error.
int iz_external_scan(const IzExternalSource *, bool (*cancelled)(void *),
                     bool (*found)(const IzExternalGame *, void *), IzExternalFileFound, void *ctx, unsigned *invalid);
#ifdef __cplusplus
}
#endif
