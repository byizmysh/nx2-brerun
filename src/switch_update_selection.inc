/* Adjacent NSP/NSZ updates default to enabled. Source archives are never renamed. */
static bool update_config_path(const char *source, char path[IZ_ARCHIVE_PATH_CAP]) {
    size_t base = 0;
    const IzArchiveKind kind = iz_archive_kind(source, &base);
    if (kind != IZ_ARCHIVE_NSP && kind != IZ_ARCHIVE_NSZ) return false;
    const int n = snprintf(path, IZ_ARCHIVE_PATH_CAP, "%.*s.update.cfg", (int)base, source);
    return n > 0 && n < IZ_ARCHIVE_PATH_CAP;
}

bool iz_archive_updates_enabled(const char *source, bool *enabled) {
    char path[IZ_ARCHIVE_PATH_CAP + 16];
    *enabled = true;
    if (!update_config_path(source, path)) {
        const IzArchiveKind kind = iz_archive_kind(source, NULL);
        return kind != IZ_ARCHIVE_NSP && kind != IZ_ARCHIVE_NSZ;
    }
    struct stat st;
    if (lstat(path, &st)) {
        if (errno != ENOENT) return false;
        strcat(path, ".previous");
        if (lstat(path, &st)) return errno == ENOENT;
    }
    static const char header[] = "BreRun adjacent update v1\nEnabled: ";
    if (!S_ISREG(st.st_mode) || st.st_size != sizeof(header) + 1) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char data[sizeof(header) + 1];
    bool ok = fread(data, 1, sizeof data, f) == sizeof data && !ferror(f);
    if (fclose(f)) ok = false;
    ok = ok && !memcmp(data, header, sizeof header - 1) &&
         (data[sizeof header - 1] == '0' || data[sizeof header - 1] == '1') && data[sizeof header] == '\n';
    if (ok) *enabled = data[sizeof header - 1] == '1';
    return ok;
}

bool iz_archive_set_updates_enabled(const char *source, bool enabled) {
    char path[IZ_ARCHIVE_PATH_CAP], temporary[IZ_ARCHIVE_PATH_CAP + 16], previous[sizeof temporary];
    if (!update_config_path(source, path)) return false;
    snprintf(temporary, sizeof temporary, "%s.tmp", path);
    snprintf(previous, sizeof previous, "%s.previous", path);
    struct stat st;
    const int status = lstat(path, &st);
    if ((!status && !S_ISREG(st.st_mode)) || (status && errno != ENOENT)) return false;
    const bool active = !status;
    if (!lstat(temporary, &st)) {
        if (!S_ISREG(st.st_mode) || unlink(temporary)) return false;
    } else if (errno != ENOENT) return false;
    const int fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return false;
    FILE *f = fdopen(fd, "wb");
    if (!f) { close(fd); unlink(temporary); return false; }
    bool ok = fprintf(f, "BreRun adjacent update v1\nEnabled: %d\n", enabled ? 1 : 0) > 0 &&
              !fflush(f) && !fsync(fileno(f));
    if (fclose(f)) ok = false;
    bool moved = false;
    if (ok && active) {
        moved = (!unlink(previous) || errno == ENOENT) && !rename(path, previous);
        ok = moved;
    }
    if (ok) ok = !rename(temporary, path);
    if (!ok && moved && lstat(path, &st) && errno == ENOENT) rename(previous, path);
    unlink(ok ? previous : temporary);
    return ok;
}
