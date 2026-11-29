#include "diagnostic_log.h"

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

bool iz_read_diagnostic_log(const char *path, IzDiagnosticLog *log, const char **error) {
    FILE *file = fopen(path, "rb");
    if (!file) {
        *error = errno == ENOENT ? "This log has not been created yet." : "Could not open the log on the SD card.";
        return false;
    }
    const char *reason = "Could not read the log on the SD card.";
    char *data = NULL;
    const off_t size = fseeko(file, 0, SEEK_END) ? -1 : ftello(file);
    if (size <= 0) {
        if (!size) reason = "This log is empty.";
        goto fail;
    }

    const off_t offset = size > DIAGNOSTIC_LOG_LIMIT ? size - DIAGNOSTIC_LOG_LIMIT : 0;
    if (fseeko(file, offset ? offset - 1 : 0, SEEK_SET)) goto fail;
    const int before = offset ? fgetc(file) : '\n';
    if (before == EOF) goto fail;
    size_t length = (size_t)(size - offset);
    data = malloc(length + 1);
    if (!data) {
        reason = "Not enough memory to open this log.";
        goto fail;
    }
    if (fread(data, 1, length, file) != length) goto fail;
    fclose(file);

    if (before != '\n') {
        const char *newline = memchr(data, '\n', length - 1);
        if (newline) {
            const size_t skip = (size_t)(newline - data) + 1;
            length -= skip;
            memmove(data, data + skip, length);
        }
    }
    size_t lines = 1, width = 0, longest = 0;
    for (size_t i = 0; i < length; ++i) {
        const unsigned char c = (unsigned char)data[i];
        if (c == '\n') {
            if (i + 1 < length) ++lines;
            if (width > longest) longest = width;
            width = 0;
        } else {
            if (c < ' ' || c == 127) data[i] = ' ';
            ++width;
        }
    }
    data[length] = '\0';
    *log = (IzDiagnosticLog){data, lines, width > longest ? width : longest, offset != 0};
    return true;

fail:
    fclose(file);
    free(data);
    *error = reason;
    return false;
}

static bool copy_log(const char *source, int fd) {
    FILE *out = fdopen(fd, "wb");
    if (!out) {
        close(fd);
        return false;
    }
    FILE *in = fopen(source, "rb");
    bool ok = in != NULL;
    unsigned char buffer[8192];
    while (ok) {
        const size_t count = fread(buffer, 1, sizeof(buffer), in);
        ok = !ferror(in) && fwrite(buffer, 1, count, out) == count;
        if (count < sizeof(buffer)) break;
    }
    if (in) fclose(in);
    if (ok) ok = !fflush(out) && !fsync(fd);
    if (fclose(out)) ok = false;
    return ok;
}

bool iz_export_diagnostic_log(const char *source, const char *directory, const char *title,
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
        if (copy_log(source, fd) && !rename(temp, target)) {
            strcpy(name, label);
            return true;
        }
        unlink(temp);
        return false;
    }
    return false;
}
