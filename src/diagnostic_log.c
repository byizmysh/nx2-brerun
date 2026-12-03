#include "diagnostic_log.h"
#include "direct_crash_paths.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

enum { DIAGNOSTIC_LOG_LIMIT = 64 * 1024 };

bool iz_diagnostic_previous_log_path(char *path, size_t capacity) {
    static const char leaf[] = "/log.prev.txt";
    const size_t length = strnlen(path, capacity);
    if (length == capacity || capacity - length < sizeof leaf) return false;
    memcpy(path + length, leaf, sizeof leaf);
    struct stat status;
    return !lstat(path, &status) && S_ISREG(status.st_mode) && status.st_size > 0;
}

bool iz_diagnostic_crash_path(char *path, size_t capacity, bool previous) {
    const size_t length = strnlen(path, capacity);
    // Reserve room for the longest name even when opening a stable report.
    if (length == capacity || capacity - length < sizeof("/" IZ_CRASH_RETIRED)) return false;
    struct stat status;
    memcpy(path + length, "/" IZ_CRASH_CURRENT, sizeof("/" IZ_CRASH_CURRENT));
    const bool current = !lstat(path, &status) && S_ISREG(status.st_mode) && status.st_size > 0;
    if (current && !previous) return true;

    memcpy(path + length, "/" IZ_CRASH_PREVIOUS, sizeof("/" IZ_CRASH_PREVIOUS));
    const bool prior = !lstat(path, &status) && S_ISREG(status.st_mode) && status.st_size > 0;
    if (prior && (!previous || current)) return true;
    if (previous && !current && !prior) return false;

    // A restart between the two renames may leave only the retired name
    // for the previous report. Never open an unfinished or pending report.
    memcpy(path + length, "/" IZ_CRASH_RETIRED, sizeof("/" IZ_CRASH_RETIRED));
    return !lstat(path, &status) && S_ISREG(status.st_mode) && status.st_size > 0;
}

bool iz_read_diagnostic_log(const char *path, IzDiagnosticLog *log, const char **error) {
    FILE *file = fopen(path, "rb");
    if (!file) {
        *error = errno == ENOENT ? "This log has not been created yet." : "Could not open the log on the SD card.";
        return false;
    }
    const char *reason = "Could not read the log on the SD card.";
    char *data = malloc(DIAGNOSTIC_LOG_LIMIT + 1);
    if (!data) {
        reason = "Not enough memory to open this log.";
        goto fail;
    }
    const off_t size = fseeko(file, 0, SEEK_END) ? -1 : ftello(file);
    if (!size) {
        reason = "This log is empty.";
        goto fail;
    }

    const off_t offset = size > DIAGNOSTIC_LOG_LIMIT ? size - DIAGNOSTIC_LOG_LIMIT : 0;
    size_t length = 0;
    int before = '\n';
    bool tail_unavailable = true;
    if (size > 0 && !fseeko(file, offset ? offset - 1 : 0, SEEK_SET)) {
        before = offset ? fgetc(file) : '\n';
        length = (size_t)(size - offset);
        tail_unavailable = before == EOF || fread(data, 1, length, file) != length;
    }
    if (tail_unavailable) {
        /* Reopen to read sequentially when seeking or reading the end fails. */
        fclose(file);
        file = fopen(path, "rb");
        if (!file) goto fail;
        length = fread(data, 1, DIAGNOSTIC_LOG_LIMIT, file);
        if (!length) {
            if (feof(file)) reason = "This log is empty.";
            goto fail;
        }
    }
    fclose(file);

    size_t start = 0;
    if (!tail_unavailable && before == '\r' && data[0] == '\n') {
        start = 1;  /* The CR of this separator fell outside the window. */
    } else if (!tail_unavailable && before != '\r' && before != '\n') {
        while (start < length && ((unsigned char)data[start] & 0xc0) == 0x80) ++start;
        size_t next = start;
        while (next < length && data[next] != '\r' && data[next] != '\n') ++next;
        if (next < length) {
            if (data[next++] == '\r' && next < length && data[next] == '\n') ++next;
            if (next < length) start = next;  /* Keep a single clipped line when it is all we have. */
        }
    }
    size_t used = 0, lines = 1, width = 0, longest = 0;
    for (size_t i = start; i < length; ++i) {
        unsigned char c = (unsigned char)data[i];
        if (c == '\r') {
            if (i + 1 < length && data[i + 1] == '\n') ++i;
            c = '\n';
        }
        if (c == '\n') {
            if (i + 1 < length) ++lines;
            if (width > longest) longest = width;
            width = 0;
        } else {
            if (c < ' ' || c == 127) c = ' ';
            ++width;
        }
        data[used++] = (char)c;
    }
    data[used] = '\0';
    *log = (IzDiagnosticLog){.text = data, .lines = lines, .longest_line = width > longest ? width : longest,
        .cropped = !tail_unavailable && offset != 0, .tail_unavailable = tail_unavailable};
    return true;

fail:
    if (file) fclose(file);
    free(data);
    *error = reason;
    return false;
}

static void measure_log(IzDiagnosticLog *log) {
    size_t width = 0;
    log->lines = 1;
    log->longest_line = 0;
    for (const char *p = log->text; *p; ++p) {
        if (*p == '\n') { if (p[1]) ++log->lines; width = 0; }
        else if (++width > log->longest_line) log->longest_line = width;
    }
}

bool iz_read_last_launch_log(const char *path, IzDiagnosticLog *log, const char **error) {
    if (!iz_read_diagnostic_log(path, log, error)) return false;
    if (log->cropped || log->tail_unavailable || strncmp(log->text, "Attempt ", 8)) return true;

    // Older reports could end with a neighbouring process sample after an explicit refusal.
    // The writer puts request, outcome and sample in the last three lines, after all mods.
    char *request = NULL, *outcome = NULL, *sample = NULL;
    for (char *line = log->text; line && *line;) {
        request = outcome;
        outcome = sample;
        sample = line;
        char *end = strchr(line, '\n');
        line = end ? end + 1 : NULL;
    }
    static const char refused[] = "Horizon declined the launch request.\n";
    static const char pid[] = "Host sample: PID ";
    if (request && !strncmp(request, refused, sizeof refused - 1) &&
        !strncmp(sample, pid, sizeof pid - 1) &&
        (!strncmp(outcome, "The host ", 9) || !strncmp(outcome, "Game outcome unconfirmed.", 25))) {
        *outcome = '\0';
        measure_log(log);
    }
    return true;
}

bool iz_append_diagnostic_note(IzDiagnosticLog *log, const char *note) {
    if (!log || !log->text || !note || !*note || log->cropped || log->tail_unavailable) return false;
    const size_t have = strlen(log->text), extra = strlen(note);
    if (have >= DIAGNOSTIC_LOG_LIMIT || extra >= DIAGNOSTIC_LOG_LIMIT - have) return false;
    size_t pos = have;
    char *text = realloc(log->text, have + extra + 2);
    if (!text) return false;
    if (pos && text[pos-1] != '\n') text[pos++] = '\n';
    memcpy(text + pos, note, extra + 1);
    log->text = text;
    measure_log(log);
    return true;
}

static bool copy_log(const char *source, const char *view, int fd) {
    FILE *out = fdopen(fd, "wb");
    if (!out) {
        close(fd);
        return false;
    }
    FILE *in = source ? fopen(source, "rb") : NULL;
    bool ok = in != NULL;
    if (view) {
        const size_t length = strlen(view);
        ok = length && length <= DIAGNOSTIC_LOG_LIMIT && fwrite(view, 1, length, out) == length;
    }
    unsigned char buffer[8192];
    while (in && ok) {
        const size_t count = fread(buffer, 1, sizeof(buffer), in);
        ok = !ferror(in) && fwrite(buffer, 1, count, out) == count;
        if (count < sizeof(buffer)) break;
    }
    if (in) fclose(in);
    if (ok) ok = !fflush(out) && !fsync(fd);
    if (fclose(out)) ok = false;
    return ok;
}

static bool export_log(const char *source, const char *view, const char *directory, const char *title,
                       const char *kind, char name[IZ_LOG_EXPORT_NAME_CAP]) {
    struct stat status;
    if (mkdir(directory, 0777) &&
        (errno != EEXIST || lstat(directory, &status) || !S_ISDIR(status.st_mode))) return false;

    char safe_title[65];
    size_t length = strnlen(title, sizeof(safe_title) - 1);
    while (length && ((unsigned char)title[length] & 0xc0) == 0x80) --length;
    for (size_t i = 0; i < length; ++i) {
        const unsigned char c = (unsigned char)title[i];
        safe_title[i] = c < 32 || c == 127 || strchr("<>:\"/\\|?*", c) ? '_' : (char)c;
    }
    while (length && (safe_title[length - 1] == ' ' || safe_title[length - 1] == '.')) --length;
    safe_title[length] = '\0';

    const time_t now = time(NULL);
    struct tm utc;
    char timestamp[24];
    if (!gmtime_r(&now, &utc) || !strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H%M%SZ", &utc))
        return false;
    for (unsigned i = 1; i <= 999; ++i) {
        char label[IZ_LOG_EXPORT_NAME_CAP], target[512], temp[512];
        const int count = snprintf(label, sizeof(label), "%s - %s - %s-%03u.txt",
                                   length ? safe_title : "Game", kind, timestamp, i);
        if (count < 0 || count >= (int)sizeof(label)) return false;
        const int final_size = snprintf(target, sizeof(target), "%s/%s", directory, label);
        const int temp_size = snprintf(temp, sizeof(temp), "%s/.%s.tmp", directory, label);
        if (final_size < 0 || final_size >= (int)sizeof(target) || temp_size < 0 || temp_size >= (int)sizeof(temp))
            return false;
        const int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            return false;
        }
        /* An exclusive temporary name serializes exports to the same destination. */
        const bool exists = !lstat(target, &status);
        if (exists || errno != ENOENT) {
            close(fd);
            unlink(temp);
            if (exists) continue;
            return false;
        }
        if (copy_log(source, view, fd) && !rename(temp, target)) {
            strcpy(name, label);
            return true;
        }
        unlink(temp);
        return false;
    }
    return false;
}

bool iz_export_diagnostic_log(const char *source, const char *directory, const char *title,
                              const char *kind, char name[IZ_LOG_EXPORT_NAME_CAP]) {
    return export_log(source, NULL, directory, title, kind, name);
}

bool iz_export_diagnostic_view(const IzDiagnosticLog *log, const char *directory, const char *title,
                               const char *kind, char name[IZ_LOG_EXPORT_NAME_CAP]) {
    return log && log->text && !log->cropped && !log->tail_unavailable &&
           export_log(NULL, log->text, directory, title, kind, name);
}
