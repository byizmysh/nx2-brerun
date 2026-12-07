#include <errno.h>
#include <fcntl.h>
#include <string.h>

#include "direct_crash_paths.h"

typedef enum { CRASH_MISSING, CRASH_FILE, CRASH_BLOCKED } CrashPath;
typedef struct { long long began; unsigned long long token; } CrashRun;
static CrashRun active_crash_run;

static const char crash_footer[] = "\n-- End of BreRun crash report --\n";

static bool crash_read_run(FILE *in, CrashRun *run) {
    char heading[96];
    static const char kind[] = " crash report\n";
    if (!fgets(heading, sizeof heading, in)) return false;
    const size_t length = strlen(heading);
    return length > sizeof kind && !strncmp(heading, NX2_TOOL " ", sizeof(NX2_TOOL " ") - 1) &&
        !memcmp(heading + length - (sizeof kind - 1), kind, sizeof kind) &&
        fscanf(in, "run:      %lld %llu", &run->began, &run->token) == 2 && fgetc(in) == '\n';
}

static bool crash_reported(CrashRun run) {
    if (!run.began || !run.token) return false;  // A legacy marker has no token.
    FILE *in = fopen(NX2_F(IZ_CRASH_CURRENT), "rb");
    if (!in) return false;
    CrashRun saved = {0};
    const bool match = crash_read_run(in, &saved) &&
        run.began == saved.began && run.token == saved.token;
    return !fclose(in) && match;
}

static bool crash_pending_complete(const char *path) {
    FILE *in = fopen(path, "rb");
    if (!in) return false;
    CrashRun run;
    char tail[sizeof crash_footer - 1];
    const bool complete = crash_read_run(in, &run) &&
        !fseeko(in, -(off_t)sizeof tail, SEEK_END) && fread(tail, 1, sizeof tail, in) == sizeof tail &&
        !memcmp(tail, crash_footer, sizeof tail);
    return !fclose(in) && complete;
}

static CrashPath crash_path(const char *path) {
    struct stat status;
    if (lstat(path, &status)) return errno == ENOENT ? CRASH_MISSING : CRASH_BLOCKED;
    return S_ISREG(status.st_mode) ? CRASH_FILE : CRASH_BLOCKED;
}

static bool crash_commit(void) {
    return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
}

static bool crash_move(const char *from, const char *to) {
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    // The Switch file rename service refuses an occupied destination.
    return sd && !strncmp(from, "sdmc:/", 6) && !strncmp(to, "sdmc:/", 6) &&
        R_SUCCEEDED(fsFsRenameFile(sd, from + 5, to + 5)) && crash_commit();
}

static bool crash_recover_reports(void) {
    const char *current = NX2_F(IZ_CRASH_CURRENT);
    const char *previous = NX2_F(IZ_CRASH_PREVIOUS);
    const char *retired = NX2_F(IZ_CRASH_RETIRED);
    const char *pending = NX2_F(IZ_CRASH_PENDING);
    CrashPath c = crash_path(current), p = crash_path(previous);
    const CrashPath r = crash_path(retired), n = crash_path(pending);
    if (c == CRASH_BLOCKED || p == CRASH_BLOCKED || r == CRASH_BLOCKED || n == CRASH_BLOCKED) return false;

    if (n == CRASH_MISSING) {
        if (r == CRASH_MISSING) return true;
        // A missing pending file normally means publication completed. If a
        // name is missing, keep the older report by restoring its name.
        if (!crash_commit()) return false;
        if (c == CRASH_MISSING && p == CRASH_FILE) {
            if (!crash_move(previous, current)) return false;
            c = CRASH_FILE;
            p = CRASH_MISSING;
        }
        if (c == CRASH_MISSING) return crash_move(retired, current);
        if (p == CRASH_MISSING) return crash_move(retired, previous);
        return !unlink(retired) && crash_commit();
    }

    // Only a fully written file, closed and flushed before it was renamed
    // here, can enter this branch. Confirm the name is durable before rotation.
    if (!crash_pending_complete(pending) || !crash_commit()) return false;
    bool cleanup = r == CRASH_FILE;
    if (c == CRASH_FILE) {
        if (p == CRASH_FILE) {
            if (cleanup || !crash_move(previous, retired)) return false;
            cleanup = true;
        }
        if (!crash_move(current, previous)) return false;
    }
    if (!crash_move(pending, current)) return false;
    return !cleanup || (!unlink(retired) && crash_commit());
}

static FILE *crash_open_report(void) {
    if (!crash_recover_reports()) return NULL;
    const char *writing = NX2_F(IZ_CRASH_WRITING);
    const CrashPath old = crash_path(writing);
    if (old == CRASH_BLOCKED || (old == CRASH_FILE && unlink(writing))) return NULL;
    const int fd = open(writing, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return NULL;
    FILE *out = fdopen(fd, "wb");
    if (!out) {
        close(fd);
        unlink(writing);
    }
    return out;
}

static bool crash_finish_report(FILE *out, bool ok) {
    const char *writing = NX2_F(IZ_CRASH_WRITING);
    if (ok) ok = !ferror(out) && !fflush(out) && !fsync(fileno(out));
    if (fclose(out)) ok = false;
    if (!ok) {
        unlink(writing);
        return false;
    }
    // Publish by rename only after a checked close. If commit fails after
    // that rename, leave both the old reports and the candidate for recovery.
    return crash_move(writing, NX2_F(IZ_CRASH_PENDING)) && crash_recover_reports();
}
