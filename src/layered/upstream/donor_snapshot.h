// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

// UINT32_MAX means the catalogue supplied no information about that revision.
typedef struct { uint32_t base, patch; } DonorRevision;
// Evidence from this read only. An opened CodeFS with bad metadata is
// different from a donor whose content is unavailable before launch.
typedef struct { unsigned unavailable_storages; int opened; } IzDonorAccess;
static int donor_revision_matches(DonorRevision seen, DonorRevision expected) {
    return (expected.base == UINT32_MAX || expected.base == seen.base) &&
           (expected.patch == UINT32_MAX || expected.patch == seen.patch);
}

static uint32_t donor_word(const uint8_t *bytes) {
    uint32_t value;
    memcpy(&value, bytes, sizeof value);
    return value;
}

// Snapshots are shared diagnostic copies. Bind their contents to the requested title
// and validate every referenced section before using even the flags from a cached file.
static int donor_snapshot_valid(const uint8_t *d, size_t size, uint64_t title) {
    if (!title || size < 0x80 || memcmp(d, "META", 4)) return 0;
    uint32_t aci = donor_word(d + 0x70), len = donor_word(d + 0x74);
    uint32_t acid = donor_word(d + 0x78), alen = donor_word(d + 0x7c);
    if (aci < 0x80 || aci > size || len > size - aci || len < 0x40 ||
        acid > size || alen > size - acid || memcmp(d + aci, "ACI0", 4)) return 0;
    uint64_t actual;
    memcpy(&actual, d + aci + 0x10, sizeof actual);
    if (actual != title) return 0;
    uint32_t start = donor_word(d + aci + 0x28), count = donor_word(d + aci + 0x2c);
    if (start > len || count > len - start) return 0;
    for (uint32_t at = 0; at < count;) {
        unsigned n = 2 + (d[aci + start + at] & 7);
        if (n > count - at) return 0;
        at += n;
    }
    return 1;
}

// FAT cannot replace an existing destination with rename. During either rename
// the previous complete file remains readable through donor_open_snapshot().
static FILE *donor_open_snapshot(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f || errno != ENOENT) return f;
    char previous[128];
    if (snprintf(previous, sizeof previous, "%s.prev", path) >= (int)sizeof previous) return NULL;
    return fopen(previous, "rb");
}
static int donor_store_file(const char *path, const void *data, size_t size) {
    char tmp[128], prev[128];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp ||
        snprintf(prev, sizeof prev, "%s.prev", path) >= (int)sizeof prev) return 0;
    FILE *old = fopen(path, "rb");
    const int active = old != NULL;
    if (active) {
        size_t at = 0;
        uint8_t buffer[512];
        while (at < size) {
            size_t n = size - at < sizeof buffer ? size - at : sizeof buffer;
            if (fread(buffer, 1, n, old) != n || memcmp(buffer, (const uint8_t *)data + at, n)) break;
            at += n;
        }
        int same = at == size && fgetc(old) == EOF && !ferror(old);
        fclose(old);
        if (same) return 2;
    } else if (errno != ENOENT) return 0;
    FILE *f = fopen(tmp, "wb");
    if (!f) return 0;
    int ok = fwrite(data, 1, size, f) == size && !fflush(f) && !fsync(fileno(f));
    if (fclose(f)) ok = 0;
    if (ok && active) ok = (!remove(prev) || errno == ENOENT) && !rename(path, prev);
    if (ok && rename(tmp, path)) {
        rename(prev, path);
        ok = 0;
    }
    remove(ok ? prev : tmp);
    return ok;
}

static uint32_t donor_checksum(const uint8_t *data, size_t size) {
    uint32_t hash = UINT32_C(2166136261);
    for (size_t i = 0; i < size; i++) hash = (hash ^ data[i]) * UINT32_C(16777619);
    return hash;
}
typedef struct { DonorRevision version; uint32_t checksum; } DonorStamp;

static inline void donor_save_snapshot(const char *path, const uint8_t *data, size_t size,
                                uint64_t title, DonorRevision revision) {
    if (!donor_snapshot_valid(data, size, title)) return;
    char index[112];
    if (snprintf(index, sizeof index, "%s.rev", path) >= (int)sizeof index) return;
    int saved = donor_store_file(path, data, size);
    if (!saved) return;
    if (saved == 2 && revision.base == UINT32_MAX && revision.patch == UINT32_MAX) {
        // Preserve the known revision when the catalogue is temporarily unavailable.
        // If a previous update was interrupted between the two files, repair the stamp.
        FILE *old = donor_open_snapshot(index);
        if (old) {
            DonorStamp prior;
            int same = fread(&prior, sizeof prior, 1, old) == 1 && fgetc(old) == EOF &&
                       !ferror(old) && prior.checksum == donor_checksum(data, size);
            fclose(old);
            if (same) return;
        }
    }
    DonorStamp stamp = {revision, donor_checksum(data, size)};
    donor_store_file(index, &stamp, sizeof stamp);
}

static inline size_t donor_read_snapshot(const char *path, uint8_t *data, size_t cap,
                                  uint64_t title, DonorRevision revision) {
    FILE *f = donor_open_snapshot(path);
    if (!f) return 0;
    size_t size = fread(data, 1, cap, f);
    int ok = fgetc(f) == EOF && !ferror(f);
    fclose(f);
    if (!ok || !donor_snapshot_valid(data, size, title)) return 0;
    // An older, unversioned snapshot is useful only when the system has no
    // revision to compare. With a known update, require matching evidence.
    char index[112];
    if (snprintf(index, sizeof index, "%s.rev", path) >= (int)sizeof index) return 0;
    f = donor_open_snapshot(index);
    if (!f) return errno == ENOENT && revision.base == UINT32_MAX && revision.patch == UINT32_MAX ? size : 0;
    DonorStamp stamp;
    ok = fread(&stamp, sizeof stamp, 1, f) == 1 && fgetc(f) == EOF && !ferror(f);
    fclose(f);
    return ok && donor_revision_matches(stamp.version, revision) &&
           stamp.checksum == donor_checksum(data, size) ? size : 0;
}
