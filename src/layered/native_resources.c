// SPDX-License-Identifier: GPL-2.0-or-later
#include "native_resources.h"
#include "upstream/donor_snapshot.h"
#include <fcntl.h>
#include <sys/stat.h>

// All stage roots are BreRun-created title folders. The original guest file
// and temporary file stay outside exefs, so LayeredFS never enumerates them.
typedef struct { char active[320], orig[320], temp[320]; } Paths;
static bool paths(const char *root, Paths *out) {
    return snprintf(out->active, sizeof out->active, "%s/exefs/main.npdm", root) < (int)sizeof out->active &&
           snprintf(out->orig, sizeof out->orig, "%s/.brerun-memory.original", root) < (int)sizeof out->orig &&
           snprintf(out->temp, sizeof out->temp, "%s/.brerun-memory.new", root) < (int)sizeof out->temp;
}
static int regular(const char *path) {
    struct stat s;
    if (lstat(path, &s)) return errno == ENOENT ? 0 : -1;
    return S_ISREG(s.st_mode) ? 1 : -1;
}
static bool file_hash(const char *path, uint32_t *hash) {
    uint8_t buffer[4096];
    struct stat s;
    if (lstat(path, &s) || !S_ISREG(s.st_mode) || s.st_size < 0) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t n;
    uint64_t bytes = 0;
    uint32_t value = UINT32_C(2166136261);
    while ((n = fread(buffer, 1, sizeof buffer, f))) {
        bytes += n;
        for (size_t i = 0; i < n; ++i) value = (value ^ buffer[i]) * UINT32_C(16777619);
    }
    bool ok = !ferror(f) && bytes == (uint64_t)s.st_size;
    if (fclose(f)) ok = false;
    if (ok) *hash = value;
    return ok;
}
bool iz_native_resource_descriptor_valid(const uint8_t *native, size_t size, uint64_t donor) {
    if (!donor_snapshot_valid(native, size, donor)) return false;
    // Both checked policy sections must lie wholly outside the adjustable header.
    const uint32_t acid = donor_word(native + 0x78), alen = donor_word(native + 0x7c);
    const uint32_t aci = donor_word(native + 0x70), len = donor_word(native + 0x74);
    return acid >= 0x80 && alen && ((uint64_t)aci + len <= acid || (uint64_t)acid + alen <= aci);
}
bool iz_native_resource_sizes(uint8_t *native, size_t size, uint64_t donor, uint32_t srs, uint32_t stack, uint32_t gpu, bool exact_gpu) {
    if (!iz_native_resource_descriptor_valid(native, size, donor)) return false;
    const bool grow_srs = srs > donor_word(native + 0x14) && !(srs % 4096);
    const bool grow_stack = stack > donor_word(native + 0x1c) && !(stack % 4096);
    // Zero lets the system choose the graphics allowance, including for Switch 1 titles.
    const uint32_t current_gpu = donor_word(native + 0x10);
    const bool change_gpu = gpu && !(gpu % 4096) && (exact_gpu ? gpu != current_gpu : current_gpu && gpu > current_gpu);
    if (grow_srs) memcpy(native + 0x14, &srs, sizeof srs);
    if (grow_stack) memcpy(native + 0x1c, &stack, sizeof stack);
    if (change_gpu) memcpy(native + 0x10, &gpu, sizeof gpu);
    return grow_srs || grow_stack || change_gpu;
}
bool iz_native_resource_plan(const char *stage, const uint8_t *native, size_t size, IzNativeResourceEdit *edit) {
    Paths p;
    *edit = (IzNativeResourceEdit){0};
    if ((native == NULL) != (size == 0) || !paths(stage, &p) || regular(p.orig) != 0 || regular(p.temp) != 0) return false;
    int present = regular(p.active);
    if (present < 0 || (present && !file_hash(p.active, &edit->previous))) return false;
    if (!native) {
        edit->mode = present ? IZ_NATIVE_DONOR_DEFAULTS : 0;
        return true;
    }
    edit->mode = present ? 1 : 2;
    edit->replacement = donor_checksum(native, size);
    return true;
}
bool iz_native_resource_apply(const char *stage, const uint8_t *native, size_t size, const IzNativeResourceEdit *edit) {
    Paths p;
    if (!paths(stage, &p)) return false;
    uint32_t hash;
    if (!native) {
        if (size || edit->replacement || regular(p.orig) != 0 || regular(p.temp) != 0) return false;
        if (!edit->mode) return regular(p.active) == 0;
        return edit->mode == IZ_NATIVE_DONOR_DEFAULTS && file_hash(p.active, &hash) &&
               hash == edit->previous && !rename(p.active, p.orig);
    }
    if (!size || (edit->mode != 1 && edit->mode != 2)) return false;
    int fd = open(p.temp, O_CREAT | O_EXCL | O_WRONLY, 0666);
    if (fd < 0) return false;
    size_t off = 0;
    while (off < size) {
        ssize_t n = write(fd, native + off, size - off);
        if (n <= 0) break;
        off += n;
    }
    bool ok = off == size && !fsync(fd);
    if (close(fd) || !ok) return false;
    if (edit->mode == 1 && (regular(p.orig) != 0 || !file_hash(p.active, &hash) ||
                             hash != edit->previous || rename(p.active, p.orig))) return false;
    return regular(p.active) == 0 && !rename(p.temp, p.active);
}
bool iz_native_resource_restore(const char *stage, const IzNativeResourceEdit *edit) {
    if (!edit->mode) return true;
    Paths p;
    if (!paths(stage, &p)) return false;
    int backup = regular(p.orig), active = regular(p.active), temp = regular(p.temp);
    if (backup < 0 || active < 0 || temp < 0) return false;
    uint32_t hash;
    if (edit->mode == IZ_NATIVE_DONOR_DEFAULTS) {
        // A crash before the rename or after its reversal leaves the original in place.
        // No other file is owned by this mode, even if a temporary file appears.
        if (edit->replacement || temp || backup == active) return false;
        return file_hash(backup ? p.orig : p.active, &hash) && hash == edit->previous &&
               (!backup || !rename(p.orig, p.active));
    }
    if (edit->mode != 1 && (edit->mode != 2 || backup)) return false;
    if (edit->mode == 1 && !backup) {
        // Either the swap has not started yet or restoration already completed.
        if (!active || !file_hash(p.active, &hash) || hash != edit->previous) return false;
    } else {
        if (backup && (!file_hash(p.orig, &hash) || hash != edit->previous)) return false;
        if (active && (!file_hash(p.active, &hash) || hash != edit->replacement || unlink(p.active))) return false;
        if (backup && rename(p.orig, p.active)) return false;
    }
    return !temp || !unlink(p.temp);
}
