// Rotate only a nonempty raw runtime log. All three names are private to the
// game folder; the SD rename service refuses an occupied destination.
#include <errno.h>
#include <fcntl.h>
#include <string.h>

typedef enum { LOG_MISSING, LOG_EMPTY, LOG_FILE, LOG_BLOCKED } LogPath;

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
    return sd && !strncmp(from, "sdmc:/", 6) && !strncmp(to, "sdmc:/", 6) &&
        R_SUCCEEDED(fsFsRenameFile(sd, from + 5, to + 5));
}

static bool log_move(const char *from, const char *to) {
    return log_rename(from, to) && log_commit();
}

static const char log_owner_record[] = "NX2-BRERUN-LOG-ROTATION-V1\n";

static int log_owner(const char *path) {
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    if (!S_ISREG(st.st_mode) || st.st_size != (off_t)(sizeof log_owner_record - 1)) return -1;
    int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return -1;
    char content[sizeof log_owner_record];
    const bool valid = read(fd, content, sizeof content - 1) == (ssize_t)(sizeof content - 1) &&
        !memcmp(content, log_owner_record, sizeof content - 1) && read(fd, content, 1) == 0;
    if (close(fd)) return -1;
    return valid ? 1 : -1;
}

static bool log_claim_hold(const char *path) {
    const int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) return false;
    const bool saved = write(fd, log_owner_record, sizeof log_owner_record - 1) ==
        (ssize_t)(sizeof log_owner_record - 1) && !fsync(fd);
    const bool closed = !close(fd);
    if (saved && closed && log_commit()) return true;
    // A partial receipt is not a reason to block every later launch when
    // cleanup still works. If cleanup also fails, preserve the ambiguous file.
    if (!unlink(path)) (void)log_commit();
    return false;
}

static bool log_release_hold(const char *path) {
    return !unlink(path) && log_commit();
}

static bool iz_log_rotate(void) {
    const char *current = NX2_F("log.txt");
    const char *previous = NX2_F("log.prev.txt");
    const char *held = NX2_F("log.prev.hold");
    const char *owner = NX2_F("log.prev.hold.owner");
    const LogPath c = log_path(current);
    LogPath p = log_path(previous), h = log_path(held);
    int owned = log_owner(owner);
    if (c == LOG_BLOCKED || p == LOG_BLOCKED || h == LOG_BLOCKED || owned < 0) return false;

    if (h != LOG_MISSING && !owned) return false; // Foreign or ambiguous hold: never remove it.
    if (h == LOG_MISSING && owned) {
        if (!log_release_hold(owner)) return false;
        owned = 0;
    }

    if (h != LOG_MISSING) {
        // A cut after moving the previous log left its original name free.
        // Restore the name and defer this run's rotation.
        if (p == LOG_MISSING) {
            if (!log_commit() || !log_move(held, previous)) return false;
            (void)log_release_hold(owner);
            return false;
        }
        // A cut after moving current->previous left an older third log in
        // the hold name. Confirm the new previous name before retiring it.
        if (!log_commit() || !log_release_hold(held) || !log_release_hold(owner)) return false;
        p = log_path(previous);
        h = log_path(held);
        if (p == LOG_BLOCKED || h != LOG_MISSING) return false;
    }
    if (c != LOG_FILE) return true;
    if (p == LOG_MISSING) return log_move(current, previous);
    // Establish ownership only after the no-replace rename has succeeded.
    // An FTP-created hold cannot then inherit our marker after a collision.
    if (!log_rename(previous, held)) return false;
    if (!log_commit()) {
        if (log_path(previous) == LOG_MISSING) (void)log_move(held, previous);
        return false;
    }
    if (!log_claim_hold(owner)) {
        if (log_path(previous) == LOG_MISSING && log_move(held, previous) && log_owner(owner) == 1)
            (void)log_release_hold(owner);
        return false;
    }
    if (!log_move(current, previous)) {
        // If the second move failed, the old previous log still has a safe
        // name even when restoration also fails. The current log is untouched.
        if (log_path(previous) == LOG_MISSING && log_move(held, previous))
            (void)log_release_hold(owner);
        return false;
    }
    // The new previous log is committed. A failed cleanup only leaves one
    // extra older log; the next start can retire it.
    return log_release_hold(held) && log_release_hold(owner);
}
