// A receipt is durable before rotation touches either canonical log. It
// names one no-replace hold and identifies both logs by size and SHA-256.
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <switch/crypto/sha256.h>

typedef enum { LOG_MISSING, LOG_EMPTY, LOG_FILE, LOG_BLOCKED } LogPath;

typedef struct {
    u64 length;
    unsigned char hash[SHA256_HASH_SIZE];
} LogFingerprint;

typedef struct {
    char magic[8];
    u64 token;
    LogFingerprint held, published;
    unsigned char seal[SHA256_HASH_SIZE];
} LogRotation;

static const char log_rotation_magic[8] = "NX2ROT2";
_Static_assert(offsetof(LogRotation, seal) == 96 && sizeof(LogRotation) == 128,
               "unexpected log rotation receipt layout");

static LogPath log_path(const char *path) {
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? LOG_MISSING : LOG_BLOCKED;
    if (!S_ISREG(st.st_mode)) return LOG_BLOCKED;
    return st.st_size ? LOG_FILE : LOG_EMPTY;
}

static bool log_commit(void) {
    return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
}

static bool log_rename(const char *from, const char *to) {
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    // The SD service refuses to rename over another file on FAT.
    return sd && !strncmp(from, "sdmc:/", 6) && !strncmp(to, "sdmc:/", 6) &&
        R_SUCCEEDED(fsFsRenameFile(sd, from + 5, to + 5));
}

static bool log_move(const char *from, const char *to) {
    return log_rename(from, to) && log_commit();
}

static bool log_remove_committed(const char *path) {
    return !unlink(path) && log_commit();
}

static bool log_rotation_name(char path[FS_MAX_PATH], const char *receipt, u64 token, const char *suffix) {
    const int count = snprintf(path, FS_MAX_PATH, "%s.%016llx.%s", receipt, (unsigned long long)token, suffix);
    return count > 0 && count < FS_MAX_PATH;
}

static bool log_fingerprint(const char *path, LogFingerprint *result) {
    const int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st;
    bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size >= 0;
    const u64 length = ok ? (u64)st.st_size : 0;
    u64 remaining = length;
    static unsigned char block[0x8000];  // Startup only, before the writer starts.
    Sha256Context sha;
    sha256ContextCreate(&sha);
    while (ok && remaining) {
        const size_t want = remaining > sizeof block ? sizeof block : (size_t)remaining;
        const ssize_t got = read(fd, block, want);
        if (got <= 0) {
            ok = false;
            break;
        }
        sha256ContextUpdate(&sha, block, (size_t)got);
        remaining -= (u64)got;
    }
    if (ok) ok = read(fd, block, 1) == 0;
    if (close(fd) || !ok) return false;
    result->length = length;
    sha256ContextGetHash(&sha, result->hash);
    return true;
}

static bool log_same_fingerprint(const LogFingerprint *a, const LogFingerprint *b) {
    return a->length == b->length && !memcmp(a->hash, b->hash, sizeof a->hash);
}

static bool log_matches(const char *path, const LogFingerprint *expected) {
    LogFingerprint actual;
    return log_fingerprint(path, &actual) && log_same_fingerprint(&actual, expected);
}

static bool log_read_receipt(const char *path, LogRotation *rotation) {
    const int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    unsigned char extra;
    const bool read_all = read(fd, rotation, sizeof *rotation) == sizeof *rotation && read(fd, &extra, 1) == 0;
    if (close(fd) || !read_all || !rotation->token || !rotation->published.length ||
        memcmp(rotation->magic, log_rotation_magic, sizeof rotation->magic)) return false;
    unsigned char seal[SHA256_HASH_SIZE];
    sha256CalculateHash(seal, rotation, offsetof(LogRotation, seal));
    return !memcmp(seal, rotation->seal, sizeof seal);
}

static bool log_publish_receipt(const char *writing, const char *receipt, LogRotation *rotation) {
    const int fd = open(writing, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) return false;
    sha256CalculateHash(rotation->seal, rotation, offsetof(LogRotation, seal));
    const bool saved = write(fd, rotation, sizeof *rotation) == sizeof *rotation && !fsync(fd);
    const bool closed = !close(fd);
    if (saved && closed && log_rename(writing, receipt)) return log_commit();
    // No canonical log has moved. A cut or failed cleanup can leave this
    // operation's unused staging file, which later rotations never consult.
    (void)log_remove_committed(writing);
    return false;
}

static bool log_finish_rotation(const char *previous, const char *receipt, const char *held,
                                const LogRotation *rotation, bool moves_confirmed) {
    const LogPath h = log_path(held);
    if (h == LOG_MISSING) return log_remove_committed(receipt);
    if (h == LOG_BLOCKED || !log_matches(held, &rotation->held)) return false;
    const LogPath p = log_path(previous);
    if (p == LOG_MISSING) {
        // The second move has not completed. Restore the complete old log.
        if (!log_move(held, previous)) return false;
    } else {
        if (p == LOG_BLOCKED || !log_matches(previous, &rotation->published)) return false;
        // After a restart, equal fingerprints cannot prove that the first
        // no-replace move succeeded. Preserve an indistinguishable hold.
        const bool ambiguous = !moves_confirmed && log_same_fingerprint(&rotation->held, &rotation->published);
        if (!ambiguous && !log_remove_committed(held)) return false;
    }
    return log_remove_committed(receipt);
}

static bool log_recover_rotation(const char *previous, const char *receipt) {
    const LogPath state = log_path(receipt);
    if (state == LOG_MISSING) return true;
    if (state != LOG_FILE) return false;
    LogRotation rotation;
    char held[FS_MAX_PATH];
    return log_read_receipt(receipt, &rotation) && log_rotation_name(held, receipt, rotation.token, "hold") &&
        log_commit() && log_finish_rotation(previous, receipt, held, &rotation, false);
}

static bool iz_log_rotate(void) {
    const char *current = NX2_F("log.txt");
    const char *previous = NX2_F("log.prev.txt");
    // Legacy log.prev.hold and its constant receipt establish no byte identity.
    // Leave them independently intact, even when either is malformed or absent.
    char receipt[FS_MAX_PATH];
    const int count = snprintf(receipt, sizeof receipt, "%s.rotate", previous);
    if (count < 0 || count >= FS_MAX_PATH || !log_recover_rotation(previous, receipt)) return false;
    const LogPath c = log_path(current), p = log_path(previous);
    if (c == LOG_BLOCKED || p == LOG_BLOCKED) return false;
    if (c != LOG_FILE) return true;
    if (p == LOG_MISSING) return log_move(current, previous);

    char held[FS_MAX_PATH], writing[FS_MAX_PATH];
    LogRotation rotation = {.token = randomGet64()};
    memcpy(rotation.magic, log_rotation_magic, sizeof rotation.magic);
    if (!rotation.token || !log_rotation_name(held, receipt, rotation.token, "hold") ||
        !log_rotation_name(writing, receipt, rotation.token, "new") ||
        log_path(held) != LOG_MISSING || !log_fingerprint(previous, &rotation.held) ||
        !log_fingerprint(current, &rotation.published) || !rotation.published.length ||
        !log_publish_receipt(writing, receipt, &rotation)) return false;

    if (!log_rename(previous, held)) {
        if (log_path(held) == LOG_MISSING) (void)log_remove_committed(receipt);
        return false;
    }
    if (!log_commit()) return false;
    if (!log_move(current, previous)) {
        // A missing destination permits rollback. An occupied one may be
        // foreign or may be our uncommitted move, so defer to recovery.
        if (log_path(previous) == LOG_MISSING)
            (void)log_finish_rotation(previous, receipt, held, &rotation, false);
        return false;
    }
    return log_finish_rotation(previous, receipt, held, &rotation, true);
}
