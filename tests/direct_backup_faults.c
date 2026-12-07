#define _GNU_SOURCE
#include "save_backup.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static enum { NORMAL, SHORT_DIR, DIR_ERROR, SHORT_FILE, CORRUPT_COPY, FULL_CARD, FINAL_FLUSH, COLLISION } fault;
static const char *source_path, *backup_path;
static bool fired;
static unsigned files_seen;

static bool match_fd(int fd, const char *path, bool prefix) {
    char link[64], actual[2048];
    const int saved = errno;
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    const ssize_t size = readlink(link, actual, sizeof actual - 1);
    errno = saved;
    if (size < 0 || (size_t)size >= sizeof actual - 1) return false;
    actual[size] = 0;
    const char *start = strstr(actual, path);
    return start && (prefix || !strcmp(start, path));
}

struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *dir) {
    if ((fault == SHORT_DIR || fault == DIR_ERROR) && match_fd(dirfd(dir), source_path, false)) {
        if (files_seen && !fired) { fired = true; errno = fault == SHORT_DIR ? 0 : EIO; return NULL; }
        struct dirent *entry = __real_readdir(dir);
        if (entry && strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) ++files_seen;
        return entry;
    }
    return __real_readdir(dir);
}

size_t __real_fread(void *, size_t, size_t, FILE *);
size_t __wrap_fread(void *out, size_t size, size_t n, FILE *in) {
    if (fault == SHORT_FILE && !fired && n > 3 && match_fd(fileno(in), source_path, true)) {
        fired = true;
        return __real_fread(out, size, 3, in);
    }
    return __real_fread(out, size, n, in);
}

size_t __real_fwrite(const void *, size_t, size_t, FILE *);
size_t __wrap_fwrite(const void *in, size_t size, size_t n, FILE *out) {
    if ((fault == CORRUPT_COPY || fault == FULL_CARD) && !fired && size == 1 && n &&
        match_fd(fileno(out), "/.pending-", true)) {
        fired = true;
        if (fault == FULL_CARD) { errno = ENOSPC; return 0; }
        unsigned char different = *(const unsigned char *)in ^ 1;
        if (__real_fwrite(&different, 1, 1, out) != 1) return 0;
        return 1 + __real_fwrite((const unsigned char *)in + 1, 1, n - 1, out);
    }
    return __real_fwrite(in, size, n, out);
}

int __real_renameat2(int, const char *, int, const char *, unsigned);
static bool published;
int __wrap_renameat2(int from_fd, const char *from, int to_fd, const char *to, unsigned flags) {
    if (backup_path && strstr(from, "/.pending-") && strstr(to, backup_path)) {
        if (fault == COLLISION) {
            assert(!mkdir(to, 0700));
            fired = true;
        }
        int rc = __real_renameat2(from_fd, from, to_fd, to, flags);
        published = rc == 0;
        return rc;
    }
    return __real_renameat2(from_fd, from, to_fd, to, flags);
}

int __real_fsync(int);
int __wrap_fsync(int fd) {
    if (fault == FINAL_FLUSH && published && match_fd(fd, backup_path, false)) {
        fired = true; errno = EIO; return -1;
    }
    return __real_fsync(fd);
}

static unsigned directories(const char *path) {
    DIR *dir = opendir(path);
    assert(dir);
    unsigned count = 0;
    struct dirent *d;
    while ((d = readdir(dir))) {
        if (!strcmp(d->d_name, ".") || !strcmp(d->d_name, "..")) continue;
        assert(d->d_name[0] != '.');
        ++count;
    }
    assert(!closedir(dir));
    return count;
}

void check_direct_backup_faults(const char *self, uint64_t id, const char *data,
                                const char *source, const char *backups) {
    char file[1024], check[32], label[IZ_SAVE_BACKUP_LABEL_SIZE];
    const char content[] = "save fixture on SD";
    snprintf(file, sizeof file, "%s/backup-fault.sav", source);
    FILE *f = fopen(file, "wb");
    assert(f && fwrite(content, 1, sizeof content, f) == sizeof content && !fclose(f));
    source_path = source; backup_path = backups;
    unsigned expected = directories(backups);
    for (int i = SHORT_DIR; i <= COLLISION; ++i) {
        fault = i; files_seen = 0; fired = published = false;
        IzSaveBackupResult rc = iz_backup_saves(self, id, label);
        assert(fired);
        fault = NORMAL;
        if (i == FINAL_FLUSH) {
            assert(rc == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED && *label);
            char saved[1024];
            snprintf(saved, sizeof saved, "%s/backups/%s/backup-fault.sav", data, label);
            f = fopen(saved, "rb");
            assert(f && fread(check, 1, sizeof check, f) == sizeof content &&
                   !memcmp(check, content, sizeof content) && !fclose(f));
            ++expected;
        } else {
            assert(rc == IZ_SAVE_BACKUP_ERROR && !*label);
            if (i == COLLISION) ++expected;
        }
        assert(directories(backups) == expected);
        f = fopen(file, "rb");
        assert(f && fread(check, 1, sizeof check, f) == sizeof content &&
               !memcmp(check, content, sizeof content) && !fclose(f));
    }
    assert(iz_backup_saves(self, id, label) == IZ_SAVE_BACKUP_DONE && directories(backups) == expected + 1);
    puts("Direct backup: partial directory/file reads, I/O errors, altered bytes, full media, final commit failure, no-replace and retry passed.");
}
