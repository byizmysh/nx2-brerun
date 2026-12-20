// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __SWITCH__
#include <switch/crypto/sha256.h>
#include <switch/runtime/devices/fs_dev.h>
#else
#include <openssl/evp.h>
#endif

#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#if defined(__linux__) && !defined(__SWITCH__)
#include <sys/syscall.h>
#include <linux/fs.h>
#endif

#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif

typedef struct {
#ifdef __SWITCH__
    Sha256Context context;
#else
    EVP_MD_CTX *context;
#endif
} Digest;

static inline bool digest_begin(Digest *hash) {
#ifdef __SWITCH__
    sha256ContextCreate(&hash->context);
    return true;
#else
    hash->context = EVP_MD_CTX_new();
    return hash->context && EVP_DigestInit_ex(hash->context, EVP_sha256(), NULL) == 1;
#endif
}

static inline bool digest_add(Digest *hash, const void *data, size_t size) {
#ifdef __SWITCH__
    sha256ContextUpdate(&hash->context, data, size);
    return true;
#else
    return EVP_DigestUpdate(hash->context, data, size) == 1;
#endif
}

static inline bool digest_end(Digest *hash, unsigned char output[32]) {
#ifdef __SWITCH__
    sha256ContextGetHash(&hash->context, output);
    return true;
#else
    unsigned length = 0;
    const bool ok = EVP_DigestFinal_ex(hash->context, output, &length) == 1 && length == 32;
    EVP_MD_CTX_free(hash->context);
    hash->context = NULL;
    return ok;
#endif
}

static inline void digest_discard(Digest *hash) {
#ifndef __SWITCH__
    EVP_MD_CTX_free(hash->context);
    hash->context = NULL;
#else
    (void)hash;
#endif
}

static inline bool present(const char *path) {
    struct stat status;
    if (!lstat(path, &status)) return true;
    return errno != ENOENT;
}

static inline bool durable_file(FILE *file) {
    const bool ok = !ferror(file) && !fflush(file) && !fsync(fileno(file));
    return !fclose(file) && ok;
}

static inline bool durable_directory(const char *path) {
#ifdef __SWITCH__
    (void)path;
    return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
#else
    const int fd = open(path, O_RDONLY | O_DIRECTORY);
    if (fd < 0) return false;
    const bool ok = !fsync(fd);
    return !close(fd) && ok;
#endif
}

static inline bool publish(const char *pending, const char *target, bool directory) {
    if (present(target)) { errno = EEXIST; return false; }
#ifdef __SWITCH__
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd || strncmp(pending, "sdmc:/", 6) || strncmp(target, "sdmc:/", 6)) {
        errno = EINVAL;
        return false;
    }
    const Result rc = directory ? fsFsRenameDirectory(sd, pending + 5, target + 5) :
                                  fsFsRenameFile(sd, pending + 5, target + 5);
    if (R_FAILED(rc)) { errno = EIO; return false; }
    return fsdevCommitDevice("sdmc") == 0;
#elif defined(__linux__)
    (void)directory;
    return syscall(SYS_renameat2, AT_FDCWD, pending, AT_FDCWD, target, RENAME_NOREPLACE) == 0;
#else
    (void)directory;
    errno = ENOTSUP;
    return false;
#endif
}

static inline bool hash_file_watched(const char *path, uint64_t expected, unsigned char output[32],
                                     bool (*cancelled)(void *), bool (*step)(void *, uint64_t), void *ctx) {
    const int fd = open(path, O_RDONLY | O_NOFOLLOW);
    FILE *file = fd >= 0 ? fdopen(fd, "rb") : NULL;
    if (!file && fd >= 0) close(fd);
    if (!file) return false;
    struct stat status;
    bool ok = !fstat(fileno(file), &status) && S_ISREG(status.st_mode) && status.st_size >= 0 &&
              (uint64_t)status.st_size == expected;
    Digest hash = {0};
    ok = ok && digest_begin(&hash);
    const size_t block_size = 256 * 1024;
    unsigned char *block = ok ? malloc(block_size) : NULL;
    ok = ok && block;
    uint64_t done = 0;
    while (ok && done < expected) {
        if (cancelled && cancelled(ctx)) {
            ok = false;
            break;
        }
        const size_t want = expected - done < block_size ? (size_t)(expected - done) : block_size;
        ok = fread(block, 1, want, file) == want && digest_add(&hash, block, want);
        done += want;
        if (ok && step && !step(ctx, done)) ok = false;
    }
    if (ok) ok = fgetc(file) == EOF && !ferror(file);
    if (ok) ok = digest_end(&hash, output);
    else digest_discard(&hash);
    free(block);
    if (fclose(file)) ok = false;
    return ok;
}

static inline bool hash_file_interruptible(const char *path, uint64_t expected, unsigned char output[32],
                                          bool (*cancelled)(void *), void *ctx) {
    return hash_file_watched(path, expected, output, cancelled, NULL, ctx);
}

static inline bool hash_file(const char *path, uint64_t expected, unsigned char output[32]) {
    return hash_file_interruptible(path, expected, output, NULL, NULL);
}
