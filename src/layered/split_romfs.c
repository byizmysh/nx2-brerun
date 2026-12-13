// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "split_romfs.h"
#include "loose_exefs.h"
#include "recovery_paths.h"
#include "prepared_state.h"
#include "../boot.h"
#include "../sd_rename.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef __SWITCH__
#include <openssl/sha.h>
#define sha256CalculateHash(out, data, n) SHA256((const unsigned char *)(data), (n), (out))
#endif

// This mirrors the Direct loader's numbered input limit. Never join or copy
// the image. Each rename stays on microSD and must have an empty destination.
enum { MAX_PARTS = 16, SAMPLE = 4096 };
typedef struct {
    char magic[8], home[256];
    uint64_t title, bytes, sizes[MAX_PARTS];
    unsigned char samples[MAX_PARTS][32];
    uint32_t count;
    unsigned char digest[32];
} SplitRecord;

static bool commit(void) {
#ifdef __SWITCH__
    return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
#else
    return true;
#endif
}

static bool missing(const char *path) {
    struct stat st;
    return lstat(path, &st) && errno == ENOENT;
}

bool iz_split_pending(void) { return !missing(IZ_LFS_SPLIT_RECORD); }

// Fast identity check for recovery, not a full-image integrity digest.
static bool sample(const char *path, uint64_t size, unsigned char digest[32]) {
    unsigned char data[2 * SAMPLE];
    const size_t n = size > SAMPLE ? SAMPLE : (size_t)size;
    const int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st;
    const bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 0 &&
        (uint64_t)st.st_size == size && read(fd, data, n) == (ssize_t)n &&
        lseek(fd, (off_t)(size - n), SEEK_SET) == (off_t)(size - n) && read(fd, data + n, n) == (ssize_t)n;
    if (close(fd) || !ok) return false;
    sha256CalculateHash(digest, data, n * 2);
    return true;
}

static void names(const SplitRecord *r, unsigned i, char flat[288], char nested[288]) {
    snprintf(flat, 288, "%s/romfs.bin.%02u", r->home, i);
    snprintf(nested, 288, "%s/.brerun-romfs/%02u", r->home, i);
}

// Reject gaps, stray numbered files, two competing representations and
// extra files in the temporary directory, including empty/symlink entries.
static bool list_parts(const char *path, bool flat, uint64_t *mask) {
    DIR *dir = opendir(path);
    if (!dir) return false;
    bool ok = true;
    *mask = 0;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) { ok = errno == 0; break; }
        const char *s = entry->d_name;
        if (!strcmp(s, ".") || !strcmp(s, "..")) continue;
        if (flat) {
            if (strncasecmp(s, "romfs.bin.", 10)) continue;
            if (strncmp(s, "romfs.bin.", 10)) { ok = false; break; }
            s += 10;
        }
        if (strlen(s) != 2 || strspn(s, "0123456789") != 2) { ok = false; break; }
        unsigned i = (s[0] - '0') * 10 + s[1] - '0';
        if (i >= (flat ? MAX_PARTS : 64) || (*mask & (UINT64_C(1) << i))) { ok = false; break; }
        *mask |= UINT64_C(1) << i;
    }
    return !closedir(dir) && ok;
}

bool iz_split_directory(const char *path, uint64_t *bytes, unsigned *parts) {
    uint64_t mask, total = 0, width = 0;
    struct stat st;
    if (lstat(path, &st) || !S_ISDIR(st.st_mode) || !list_parts(path, false, &mask) ||
        !mask || (mask & (mask + 1))) return false;
    unsigned n = 0;
    for (; mask; mask >>= 1, ++n) {
        char leaf[512];
        int k = snprintf(leaf, sizeof leaf, "%s/%02u", path, n);
        if (k < 0 || (size_t)k >= sizeof leaf || lstat(leaf, &st) || !S_ISREG(st.st_mode) ||
            st.st_size <= 0 || (uint64_t)st.st_size > INT64_MAX - total) return false;
        uint64_t size = (uint64_t)st.st_size;
        if (!n) width = size;
        if (size > width || (mask > 1 && size != width)) return false;
        total += size;
    }
    *bytes = total;
    *parts = n;
    return true;
}

static bool inspect(const char *home, uint64_t title, SplitRecord *r, bool fingerprint) {
    if (!iz_loose_game_dir(home, title)) return false;
    char flat[288], nested[288];
    snprintf(flat, sizeof flat, "%s/romfs.bin", home);
    snprintf(nested, sizeof nested, "%s/romfs", home);
    uint64_t mask;
    if (!missing(flat) || !missing(nested) || !list_parts(home, true, &mask) || !mask || (mask & (mask + 1))) return false;
    snprintf(nested, sizeof nested, "%s/.brerun-romfs", home);
    if (!missing(nested)) return false;
    snprintf(nested, sizeof nested, "%s/" IZ_PREPARE_INTENT_NAME, home);
    if (!missing(nested)) return false;
    memset(r, 0, sizeof *r);
    strcpy(r->magic, "BRSPL1");
    strcpy(r->home, home);
    r->title = title;
    for (; mask; mask >>= 1, ++r->count) {
        unsigned i = r->count;
        names(r, i, flat, nested);
        struct stat st;
        if (lstat(flat, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
            (uint64_t)st.st_size > INT64_MAX - r->bytes) return false;
        r->sizes[i] = st.st_size;
        if (i && (r->sizes[i] > r->sizes[0] || (mask > 1 && r->sizes[i] != r->sizes[0]))) return false;
        if (fingerprint && !sample(flat, r->sizes[i], r->samples[i])) return false;
        r->bytes += r->sizes[i];
    }
    uint64_t checked, found;
    return iz_probe_loose(home, &checked, &found) && checked == r->bytes && found == title;
}

bool iz_split_probe(const char *home, uint64_t title, uint64_t *bytes, unsigned *parts) {
    SplitRecord r;
    if (!inspect(home, title, &r, false)) return false;
    *bytes = r.bytes;
    *parts = r.count;
    return true;
}

static bool load(SplitRecord *r) {
    struct stat st;
    if (lstat(IZ_LFS_SPLIT_RECORD, &st) || !S_ISREG(st.st_mode) || st.st_size != sizeof *r) return false;
    FILE *f = fopen(IZ_LFS_SPLIT_RECORD, "rb");
    if (!f) return false;
    const bool ok = fread(r, 1, sizeof *r, f) == sizeof *r && !ferror(f);
    if (fclose(f) || !ok || memcmp(r->magic, "BRSPL1", 7) || !r->count || r->count > MAX_PARTS) return false;
    unsigned char hash[32];
    sha256CalculateHash(hash, r, offsetof(SplitRecord, digest));
    return !memcmp(hash, r->digest, sizeof hash) && iz_loose_game_dir(r->home, r->title);
}

static bool publish(SplitRecord *r) {
    sha256CalculateHash(r->digest, r, offsetof(SplitRecord, digest));
    char tmp[128];
    int fd = -1;
    for (unsigned i = 0; i < 32; ++i) {
        snprintf(tmp, sizeof tmp, IZ_LFS_SPLIT_RECORD ".tmp-%u", i);
        fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        if (fd >= 0 || errno != EEXIST) break;
    }
    if (fd < 0) return false;
    const bool ok = write(fd, r, sizeof *r) == sizeof *r && !fsync(fd);
    if (close(fd) || !ok || !commit() || !iz_sd_rename_no_replace(tmp, IZ_LFS_SPLIT_RECORD, false)) return false;
    SplitRecord check;
    return commit() && load(&check) && !memcmp(r, &check, sizeof check);
}

// The final directory rename is the commit point. Before it a restart undoes
// the moves. After it a restart verifies the common layout and keeps it.
static bool restore(void) {
    SplitRecord r;
    if (!load(&r)) return false;
    char dir[288], final[288], flat[288], nested[288];
    snprintf(dir, sizeof dir, "%s/.brerun-romfs", r.home);
    snprintf(final, sizeof final, "%s/romfs.bin", r.home);
    struct stat st;
    uint64_t original, staged = 0;
    const bool published = !missing(final);
    if (published && !missing(dir)) return false;
    if (published) strcpy(dir, final);
    const bool exists = !lstat(dir, &st);
    if (exists ? (!S_ISDIR(st.st_mode) || !list_parts(dir, false, &staged)) : (published || errno != ENOENT)) return false;
    if (!list_parts(r.home, true, &original) || (published && original) || (original & staged) ||
        (original | staged) != (1u << r.count) - 1) return false;
    for (unsigned i = 0; i < r.count; ++i) {
        unsigned char digest[32];
        names(&r, i, flat, nested);
        if (published) snprintf(nested, sizeof nested, "%s/romfs.bin/%02u", r.home, i);
        if (!sample(staged & (1u << i) ? nested : flat, r.sizes[i], digest) ||
            memcmp(digest, r.samples[i], sizeof digest)) return false;
    }
    if (published) {
        uint64_t bytes, title;
        if (!iz_probe_loose(r.home, &bytes, &title) || bytes != r.bytes || title != r.title || !commit()) return false;
    } else {
        for (unsigned i = r.count; i-- > 0;) {
            if (!(staged & (1u << i))) continue;
            names(&r, i, flat, nested);
            if (!iz_sd_rename_no_replace(nested, flat, false)) return false;
        }
        if ((exists && rmdir(dir)) || !commit()) return false;
        SplitRecord check;
        if (!inspect(r.home, r.title, &check, true) || memcmp(&r, &check, offsetof(SplitRecord, digest))) return false;
    }
    return !unlink(IZ_LFS_SPLIT_RECORD) && commit();
}

bool iz_split_restore(char *error, size_t room) {
    if (!iz_split_pending() || restore()) return true;
    snprintf(error, room, "Could not restore the split RomFS names. Keep the game files and " IZ_LFS_SPLIT_RECORD ". Reopen BreRun to retry.");
    return false;
}

bool iz_split_stage(const char *home, uint64_t title, uint64_t bytes, unsigned parts, char *error, size_t room) {
    SplitRecord r;
    if (iz_split_pending() || !inspect(home, title, &r, true) || r.bytes != bytes || r.count != parts) {
        snprintf(error, room, "Split RomFS changed or is incomplete. Check all romfs.bin.NN files and reopen BreRun.");
        return false;
    }
    if (!publish(&r)) {
        snprintf(error, room, "Could not confirm the split RomFS recovery record. No parts moved. Reopen BreRun.");
        return false;
    }
    char dir[288], final[288], flat[288], nested[288];
    snprintf(dir, sizeof dir, "%s/.brerun-romfs", r.home);
    snprintf(final, sizeof final, "%s/romfs.bin", r.home);
    bool ok = !mkdir(dir, 0777);
    for (unsigned i = 0; ok && i < parts; ++i) {
        names(&r, i, flat, nested);
        ok = iz_sd_rename_no_replace(flat, nested, false);
    }
    uint64_t total;
    unsigned count;
    if (ok && commit() && iz_split_directory(dir, &total, &count) && total == bytes && count == parts &&
        iz_sd_rename_no_replace(dir, final, true)) return iz_split_restore(error, room);
    snprintf(error, room, "Could not arrange the split RomFS files. No game was started.");
    iz_split_restore(error, room);
    return false;
}
