// SPDX-License-Identifier: GPL-2.0-or-later
#include "sd_parts.h"
#include "sd_image_name.h"
#include "switch_archive_internal.h"

#include "checked_file_io.h"

enum { PATH_CAP = 512, BLOCK = 256 * 1024, MAX_PARTS = NUP_PART_LIMIT };
static const uint64_t PART_MAX = UINT64_C(0xff000000);
static bool path_ok(const char *path) {
    if (!path || !*path || strlen(path) >= PATH_CAP - 32 || strpbrk(path, "\r\n\t\\") ||
        strstr(path, "//") || path[strlen(path) - 1] == '/') return false;
    const char *part = path[0] == '/' ? path + 1 : path;
    while (*part) {
        const char *end = strchr(part, '/');
        const size_t n = end ? (size_t)(end - part) : strlen(part);
        if (n == 1 && part[0] == '.') return false;
        if (n == 2 && part[0] == '.' && part[1] == '.') return false;
        if (!end) break;
        part = end + 1;
    }
#ifdef __SWITCH__
    if (strncmp(path, "sdmc:/", 6)) return false;
#endif
    return true;
}

static bool parent_dir(const char *path, char parent[PATH_CAP]) {
    const char *slash = strrchr(path, '/');
    if (!slash || slash == path || (size_t)(slash - path) >= PATH_CAP) return false;
    memcpy(parent, path, (size_t)(slash - path));
    parent[slash - path] = 0;
    struct stat status;
    return !lstat(parent, &status) && S_ISDIR(status.st_mode);
}

static bool free_space(const char *parent, uint64_t required, IzSdPartsResult *r) {
    struct statvfs space;
    if (statvfs(parent, &space)) return true;
    const uint64_t block = space.f_frsize ? space.f_frsize : space.f_bsize;
    if (!block || space.f_bavail > UINT64_MAX / block) return true;
    r->free_known = true;
    r->free_bytes = (uint64_t)space.f_bavail * block;
    return r->free_bytes >= required;
}

typedef struct {
    IzSdPartsProgress report;
    void *user;
    IzSdPartsResult *out;
    unsigned pass;
} PartWatch;

static bool verify_progress(void *ctx, uint64_t done) {
    PartWatch *w=ctx;
    const uint64_t bytes=w->out->bytes;
    if (!w->report || w->report(w->user, w->pass*bytes + done, 3*bytes)) return true;
    w->out->status=IZ_SD_PARTS_INTERRUPTED;
    return false;
}

static bool hash_archive(IzSwitchArchive *archive, uint64_t size, unsigned char output[32], PartWatch *watch) {
    Digest hash = {0};
    bool ok = digest_begin(&hash);
    unsigned char *block = ok ? malloc(BLOCK) : NULL;
    ok = ok && block;
    for (uint64_t offset = 0; ok && offset < size;) {
        const size_t want = size - offset < BLOCK ? (size_t)(size - offset) : BLOCK;
        ok = iz_archive_read(archive, offset, block, want) && digest_add(&hash, block, want);
        offset += want;
        if (ok) ok=verify_progress(watch,offset);
    }
    if (ok) ok = digest_end(&hash, output);
    else digest_discard(&hash);
    free(block);
    return ok;
}

static bool hash_split_stage(const char *folder, const char *leaf, uint64_t size, uint64_t part_size,
                             unsigned count, unsigned char output[32], PartWatch *watch) {
    DIR *dir = opendir(folder);
    if (!dir) return false;
    unsigned seen = 0;
    bool exact = true;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) exact = false; break; }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        bool expected = false;
        for (unsigned index = 0; index < count; ++index) {
            char name[256];
            const int length = snprintf(name, sizeof name, "%s.%03u", leaf, index + 1);
            if (length > 0 && (size_t)length < sizeof name && !strcmp(entry->d_name, name)) {
                expected = true;
                ++seen;
                break;
            }
        }
        if (!expected) { exact = false; break; }
    }
    if (closedir(dir)) exact = false;
    if (!exact || seen != count) return false;
    Digest hash = {0};
    bool ok = digest_begin(&hash);
    unsigned char *block = ok ? malloc(BLOCK) : NULL;
    ok = ok && block;
    uint64_t done = 0;
    for (unsigned index = 0; ok && index < count; ++index) {
        char path[PATH_CAP];
        const int length = snprintf(path, sizeof path, "%s/%s.%03u", folder, leaf, index + 1);
        if (length < 0 || (size_t)length >= sizeof path) { ok = false; break; }
        const int fd = open(path, O_RDONLY | O_NOFOLLOW);
        FILE *file = fd >= 0 ? fdopen(fd, "rb") : NULL;
        if (!file && fd >= 0) close(fd);
        if (!file) { ok = false; break; }
        struct stat st;
        const uint64_t volume = size - done < part_size ? size - done : part_size;
        if (fstat(fileno(file), &st) || !S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size != volume)
            ok = false;
        for (uint64_t local = 0; ok && local < volume;) {
            const size_t want = volume - local < BLOCK ? (size_t)(volume - local) : BLOCK;
            ok = fread(block, 1, want, file) == want && digest_add(&hash, block, want);
            local += want;
            done += want;
            if (ok) ok=verify_progress(watch,done);
        }
        const bool ended = fgetc(file) == EOF && !ferror(file);
        if (fclose(file) || !ended) ok = false;
    }
    if (ok && done == size) ok = digest_end(&hash, output);
    else digest_discard(&hash);
    free(block);
    return ok;
}

static IzSdPartsStatus check_output(const char *source, const char *target, const char *pending,
                                    uint64_t bytes, IzSdPartsResult *r) {
    char parent[PATH_CAP];
    if (!path_ok(source) || !path_ok(target) || !parent_dir(target, parent)) return IZ_SD_PARTS_INVALID;
    if (present(target) || present(pending)) return IZ_SD_PARTS_EXISTS;
    if (!free_space(parent, bytes, r)) return IZ_SD_PARTS_NO_SPACE;
    return IZ_SD_PARTS_OK;
}

void iz_sd_parts_split(const char *source, const char *output_directory, uint64_t part_size,
                       IzSdPartsProgress progress, void *user, IzSdPartsResult *r) {
    *r = (IzSdPartsResult){.status = IZ_SD_PARTS_INVALID};
    if (!source || !output_directory || !part_size || part_size > PART_MAX ||
        !path_ok(source) || !path_ok(output_directory)) return;
    const char *leaf = strrchr(source, '/');
    leaf = leaf ? leaf + 1 : source;
    size_t base;
    if (!*leaf || strlen(leaf) > 180 || (!iz_sd_nup_stem(source, false) && (!iz_archive_kind(source, &base) || source[base]))) return;
    struct stat status;
    if (lstat(source, &status) || !S_ISREG(status.st_mode) || status.st_size <= 0) return;
    r->bytes = (uint64_t)status.st_size;
    const uint64_t count = (r->bytes - 1) / part_size + 1;
    if (count > MAX_PARTS) return;
    r->parts = (unsigned)count;
    if (snprintf(r->pending, sizeof r->pending, "%s.brerun-pending", output_directory) >=
        (int)sizeof r->pending) return;
    if (strlen(r->pending) + 1 + strlen(leaf) + 5 >= PATH_CAP) return;
    r->status = check_output(source, output_directory, r->pending, r->bytes + count * 4096, r);
    if (r->status != IZ_SD_PARTS_OK) return;
    if (progress && !progress(user, 0, 3*r->bytes)) { r->status = IZ_SD_PARTS_INTERRUPTED; return; }
    if (mkdir(r->pending, 0777)) { r->status = errno == EEXIST ? IZ_SD_PARTS_EXISTS : IZ_SD_PARTS_IO_ERROR; return; }
    const int source_fd = open(source, O_RDONLY | O_NOFOLLOW);
    struct stat opened;
    const bool same = source_fd >= 0 && !fstat(source_fd, &opened) && S_ISREG(opened.st_mode) &&
        opened.st_dev == status.st_dev && opened.st_ino == status.st_ino && opened.st_size == status.st_size;
    FILE *input = same ? fdopen(source_fd, "rb") : NULL;
    if (!input) {
        if (source_fd >= 0) close(source_fd);
        r->status = IZ_SD_PARTS_CHANGED;
        return;
    }
    unsigned char *block = malloc(BLOCK);
    Digest copied = {0};
    bool ok = block && digest_begin(&copied);
    uint64_t done = 0;
    for (unsigned index = 0; ok && index < r->parts; ++index) {
        char path[PATH_CAP];
        const int length = snprintf(path, sizeof path, "%s/%s.%03u", r->pending, leaf, index + 1);
        if (length < 0 || (size_t)length >= sizeof path) { ok = false; break; }
        const int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
        FILE *output = fd >= 0 ? fdopen(fd, "wb") : NULL;
        if (!output) { if (fd >= 0) close(fd); ok = false; break; }
        const uint64_t volume = r->bytes - done < part_size ? r->bytes - done : part_size;
        for (uint64_t local = 0; ok && local < volume;) {
            const size_t want = volume - local < BLOCK ? (size_t)(volume - local) : BLOCK;
            const size_t got = fread(block, 1, want, input);
            ok = got == want && fwrite(block, 1, got, output) == got && digest_add(&copied, block, got);
            local += got;
            done += got;
            if (ok && progress && !progress(user, done, 3*r->bytes)) {
                r->status = IZ_SD_PARTS_INTERRUPTED;
                ok = false;
            }
        }
        if (!durable_file(output)) ok = false;
    }
    if (fclose(input)) ok = false;
    if (ok) ok = digest_end(&copied, r->sha256);
    else digest_discard(&copied);
    free(block);
    if (!ok) { if (r->status != IZ_SD_PARTS_INTERRUPTED) r->status = IZ_SD_PARTS_IO_ERROR; return; }
    unsigned char actual[32], staged[32];
    PartWatch watch = {progress,user,r,1};
    if (!hash_file_watched(source, r->bytes, actual, NULL,verify_progress,&watch) || memcmp(actual, r->sha256, 32)) {
        if (r->status != IZ_SD_PARTS_INTERRUPTED) r->status = IZ_SD_PARTS_CHANGED;
        return;
    }
    watch.pass=2;
    if (!hash_split_stage(r->pending, leaf, r->bytes, part_size, r->parts, staged, &watch) ||
        memcmp(staged, actual, 32)) {
        if (r->status != IZ_SD_PARTS_INTERRUPTED) r->status = IZ_SD_PARTS_IO_ERROR;
        return;
    }
    if (!durable_directory(r->pending)) { r->status = IZ_SD_PARTS_IO_ERROR; return; }
    if (!publish(r->pending, output_directory, true)) {
        r->status = errno == EEXIST ? IZ_SD_PARTS_EXISTS : IZ_SD_PARTS_IO_ERROR;
        return;
    }
    r->status = IZ_SD_PARTS_OK;
}

void iz_sd_parts_join_ex(const char *first_part, const char *output_file, bool allow_large,
                         IzSdPartsProgress progress, void *user, IzSdPartsResult *r) {
    *r = (IzSdPartsResult){.status = IZ_SD_PARTS_INVALID};
    if (!path_ok(first_part) || !path_ok(output_file)) return;
    IzSwitchArchive input;
    if (!iz_sd_open_parts(&input, first_part)) return;
    r->bytes = iz_archive_size(&input);
    r->parts = input.parts.count;
    if (r->parts <= 1 || !r->bytes || r->bytes > UINT64_MAX/3 || snprintf(r->pending, sizeof r->pending, "%s.brerun-pending", output_file) >=
                                     (int)sizeof r->pending) { iz_archive_close(&input); return; }
    /* libnx reports free space but not whether sdmc is FAT32 or exFAT.
       Do not create a pending file until the user explicitly accepts the
       possibility that a >4 GiB single file cannot be written here. */
    if (r->bytes > UINT32_MAX && !allow_large) {
        char parent[PATH_CAP];
        if (!path_ok(output_file) || !parent_dir(output_file, parent))
            r->status = IZ_SD_PARTS_INVALID;
        else if (present(output_file) || present(r->pending))
            r->status = IZ_SD_PARTS_EXISTS;
        else
            r->status = IZ_SD_PARTS_LARGE_CONFIRM;
        iz_archive_close(&input);
        return;
    }
    r->status = check_output(first_part, output_file, r->pending, r->bytes + 4096, r);
    if (r->status != IZ_SD_PARTS_OK) { iz_archive_close(&input); return; }
    if (progress && !progress(user, 0, 3*r->bytes)) {
        r->status = IZ_SD_PARTS_INTERRUPTED;
        iz_archive_close(&input);
        return;
    }
    const int fd = open(r->pending, O_WRONLY | O_CREAT | O_EXCL, 0666);
    FILE *output = fd >= 0 ? fdopen(fd, "wb") : NULL;
    if (!output) {
        if (fd >= 0) close(fd);
        iz_archive_close(&input);
        r->status = errno == EEXIST ? IZ_SD_PARTS_EXISTS : IZ_SD_PARTS_IO_ERROR;
        return;
    }
    unsigned char *block = malloc(BLOCK);
    Digest copied = {0};
    bool ok = block && digest_begin(&copied);
    for (uint64_t offset = 0; ok && offset < r->bytes;) {
        const size_t want = r->bytes - offset < BLOCK ? (size_t)(r->bytes - offset) : BLOCK;
        ok = iz_archive_read(&input, offset, block, want) && fwrite(block, 1, want, output) == want &&
             digest_add(&copied, block, want);
        offset += want;
        if (ok && progress && !progress(user, offset, 3*r->bytes)) {
            r->status = IZ_SD_PARTS_INTERRUPTED;
            ok = false;
        }
    }
    if (!durable_file(output)) ok = false;
    iz_archive_close(&input);
    if (ok) ok = digest_end(&copied, r->sha256);
    else digest_discard(&copied);
    free(block);
    if (!ok) { if (r->status != IZ_SD_PARTS_INTERRUPTED) r->status = IZ_SD_PARTS_IO_ERROR; return; }
    unsigned char actual[32];
    PartWatch watch = {progress,user,r,1};
    if (!iz_sd_open_parts(&input, first_part) || iz_archive_size(&input) != r->bytes || input.parts.count != r->parts ||
        !hash_archive(&input, r->bytes, actual, &watch) || memcmp(actual, r->sha256, 32)) {
        iz_archive_close(&input);
        if (r->status != IZ_SD_PARTS_INTERRUPTED) r->status = IZ_SD_PARTS_CHANGED;
        return;
    }
    iz_archive_close(&input);
    char parent[PATH_CAP];
    watch.pass=2;
    if (!parent_dir(output_file, parent) || !durable_directory(parent) ||
        !hash_file_watched(r->pending, r->bytes, actual, NULL,verify_progress,&watch) || memcmp(actual, r->sha256, 32)) {
        if (r->status != IZ_SD_PARTS_INTERRUPTED) r->status = IZ_SD_PARTS_IO_ERROR;
        return;
    }
    if (!publish(r->pending, output_file, false)) {
        r->status = errno == EEXIST ? IZ_SD_PARTS_EXISTS : IZ_SD_PARTS_IO_ERROR;
        return;
    }
    r->status = IZ_SD_PARTS_OK;
}

void iz_sd_parts_join(const char *first_part, const char *output_file,
                      IzSdPartsProgress progress, void *user, IzSdPartsResult *r) {
    iz_sd_parts_join_ex(first_part, output_file, false, progress, user, r);
}
