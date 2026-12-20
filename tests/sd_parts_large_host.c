#include "sd_parts.h"
#include "switch_archive_internal.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

static uint64_t mock_size;
static uint64_t free_blocks = UINT64_C(1) << 28;
static bool fail_write;
static unsigned progress_calls;

bool __real_iz_sd_open_parts(IzSwitchArchive *, const char *);
void __real_iz_archive_close(IzSwitchArchive *);
uint64_t __real_iz_archive_size(const IzSwitchArchive *);
size_t __real_fwrite(const void *, size_t, size_t, FILE *);

bool __wrap_iz_sd_open_parts(IzSwitchArchive *archive, const char *path) {
    if (strstr(path, "mock.nsp.001")) {
        memset(archive, 0, sizeof *archive);
        strcpy(archive->path, "!mock");
        archive->parts.count = 2;
        return true;
    }
    return __real_iz_sd_open_parts(archive, path);
}

void __wrap_iz_archive_close(IzSwitchArchive *archive) {
    if (strcmp(archive->path, "!mock")) __real_iz_archive_close(archive);
}

uint64_t __wrap_iz_archive_size(const IzSwitchArchive *archive) {
    return !strcmp(archive->path, "!mock") ? mock_size : __real_iz_archive_size(archive);
}

int __wrap_statvfs(const char *path, struct statvfs *space) {
    (void)path;
    memset(space, 0, sizeof *space);
    space->f_frsize = space->f_bsize = 4096;
    space->f_bavail = free_blocks;
    return 0;
}

size_t __wrap_fwrite(const void *data, size_t size, size_t count, FILE *file) {
    if (fail_write) { errno = ENOSPC; return 0; }
    return __real_fwrite(data, size, count, file);
}

static bool cancel_at_zero(void *user, uint64_t copied, uint64_t total) {
    (void)user;
    assert(copied == 0 && total == mock_size * 3);
    ++progress_calls;
    return false;
}

static bool continue_copy(void *user, uint64_t copied, uint64_t total) {
    (void)user; (void)copied; (void)total;
    return true;
}

static void put(const char *path, const char *content) {
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    assert(fd >= 0);
    size_t size = strlen(content);
    assert(write(fd, content, size) == (ssize_t)size);
    assert(!close(fd));
}

int main(void) {
    char folder[] = "/tmp/brerun-large-XXXXXX";
    assert(mkdtemp(folder));
    char source[512], target[512], part1[512], part2[512];
    snprintf(source, sizeof source, "%s/mock.nsp.001", folder);
    snprintf(target, sizeof target, "%s/joined.nsp", folder);
    put(source, "source-kept");
    IzSdPartsResult result;

    /* Just below and at FAT32's final valid count, then 4 GiB and 4 GiB + 1. */
    const uint64_t sizes[] = {UINT32_MAX - 1, UINT32_MAX,
                              UINT64_C(1) << 32, (UINT64_C(1) << 32) + 1};
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; ++i) {
        mock_size = sizes[i];
        progress_calls = 0;
        free_blocks = UINT64_C(1) << 28;
        iz_sd_parts_join(source, target, cancel_at_zero, NULL, &result);
        assert(result.bytes == mock_size && result.parts == 2);
        if (i < 2) assert(result.status == IZ_SD_PARTS_INTERRUPTED && progress_calls == 1);
        else assert(result.status == IZ_SD_PARTS_LARGE_CONFIRM && progress_calls == 0);
        assert(access(target, F_OK) && access(result.pending, F_OK));
    }

    free_blocks = 1;
    progress_calls = 0;
    iz_sd_parts_join(source, target, cancel_at_zero, NULL, &result);
    assert(result.status == IZ_SD_PARTS_LARGE_CONFIRM && progress_calls == 0);
    assert(access(result.pending, F_OK));
    iz_sd_parts_join_ex(source, target, true, cancel_at_zero, NULL, &result);
    assert(result.status == IZ_SD_PARTS_NO_SPACE && progress_calls == 0);
    assert(access(result.pending, F_OK));

    free_blocks = UINT64_C(1) << 28;
    iz_sd_parts_join_ex(source, target, true, cancel_at_zero, NULL, &result);
    assert(result.status == IZ_SD_PARTS_INTERRUPTED && progress_calls == 1);
    assert(access(result.pending, F_OK));
    put(target, "foreign");
    iz_sd_parts_join(source, target, cancel_at_zero, NULL, &result);
    assert(result.status == IZ_SD_PARTS_EXISTS && access(result.pending, F_OK));
    assert(!unlink(target));

    snprintf(part1, sizeof part1, "%s/small.nsp.001", folder);
    snprintf(part2, sizeof part2, "%s/small.nsp.002", folder);
    put(part1, "part one");
    put(part2, "part two");
    fail_write = true;
    iz_sd_parts_join(part1, target, continue_copy, NULL, &result);
    fail_write = false;
    assert(result.status == IZ_SD_PARTS_IO_ERROR);
    assert(access(target, F_OK) && !access(result.pending, F_OK));
    char original[16] = {0};
    int fd = open(part1, O_RDONLY);
    assert(fd >= 0 && read(fd, original, sizeof original) == 8 && !close(fd));
    assert(!strcmp(original, "part one"));
    fd = open(part2, O_RDONLY);
    memset(original, 0, sizeof original);
    assert(fd >= 0 && read(fd, original, sizeof original) == 8 && !close(fd));
    assert(!strcmp(original, "part two"));
    fd = open(source, O_RDONLY);
    memset(original, 0, sizeof original);
    assert(fd >= 0 && read(fd, original, sizeof original) == 11 && !close(fd));
    assert(!strcmp(original, "source-kept"));

    assert(!unlink(result.pending));
    assert(!unlink(part1) && !unlink(part2) && !unlink(source));
    assert(!rmdir(folder));
    puts("Large Join confirmation, exact 4 GiB boundary, no pending before consent, and write failure passed.");
}
