/* Only PC exports carry a report. Snapshot and restore directories contain
 * the account folders required by the game. */
typedef struct {
    char *relative;
    off_t size;
    bool directory;
} ExportEntry;

typedef struct {
    ExportEntry *entries;
    size_t count, capacity;
} ExportInventory;

static void free_export_inventory(ExportInventory *inventory) {
    for (size_t i = 0; i < inventory->count; ++i) free(inventory->entries[i].relative);
    free(inventory->entries);
}

#ifndef __SWITCH__
static int count_real_entry(const struct dirent *entry) {
    return strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..");
}
#endif

/* The console's filesystem service reports the count independently of the
 * C directory iterator. A silently shortened listing is not a complete save. */
static bool expected_entry_count(const char *path, uint64_t *count) {
#ifdef __SWITCH__
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    FsDir dir;
    if (!sd || strncmp(path, "sdmc:/", 6) ||
        R_FAILED(fsFsOpenDirectory(sd, path + 5, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &dir)))
        return false;
    s64 total = -1;
    Result rc = fsDirGetEntryCount(&dir, &total);
    fsDirClose(&dir);
    if (R_FAILED(rc) || total < 0) return false;
    *count = (uint64_t)total;
#else
    struct dirent **items = NULL;
    int total = scandir(path, &items, count_real_entry, NULL);
    if (total < 0) return false;
    for (int i = 0; i < total; ++i) free(items[i]);
    free(items);
    *count = (uint64_t)total;
#endif
    return true;
}

static bool add_export_entry(ExportInventory *inventory, const char *relative, const struct stat *st) {
    if (inventory->count == inventory->capacity) {
        if (inventory->capacity > SIZE_MAX / 2 / sizeof *inventory->entries) return false;
        size_t next = inventory->capacity ? inventory->capacity * 2 : 32;
        void *items = realloc(inventory->entries, next * sizeof *inventory->entries);
        if (!items) return false;
        inventory->entries = items;
        inventory->capacity = next;
    }
    char *name = strdup(relative);
    if (!name) return false;
    const bool dir = S_ISDIR(st->st_mode);
    inventory->entries[inventory->count++] = (ExportEntry){name, dir ? 0 : st->st_size, dir};
    return true;
}

static bool inventory_directory(ExportInventory *inventory, const char *path, const char *relative, unsigned depth) {
    uint64_t expected;
    if (!depth || !expected_entry_count(path, &expected)) return false;
    DIR *dir = opendir(path);
    if (!dir) return false;
    uint64_t seen = 0;
    bool ok = true;
    while (ok) {
        errno = 0;
        const struct dirent *e = readdir(dir);
        if (!e) { ok = !errno && seen == expected; break; }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (++seen > expected) { ok = false; break; }
        if (!*relative && !snapshot_uid(e->d_name)) continue;
        struct stat st;
        char child[PATH_SIZE], name[PATH_SIZE];
        if (!join(child, path, e->d_name) || lstat(child, &st) ||
            (!S_ISDIR(st.st_mode) && (!*relative || !S_ISREG(st.st_mode) || st.st_size < 0))) {
            ok = false;
            break;
        }
        if (*relative) {
            if (!join(name, relative, e->d_name)) { ok = false; break; }
        } else strcpy(name, e->d_name); /* A validated 32-byte account UID. */
        ok = add_export_entry(inventory, name, &st) &&
             (!S_ISDIR(st.st_mode) || inventory_directory(inventory, child, name, depth - 1));
    }
    if (closedir(dir)) ok = false;
    return ok;
}

static int export_path_order(const void *a, const void *b) {
    return strcmp(((const ExportEntry *)a)->relative, ((const ExportEntry *)b)->relative);
}

static bool capture_export_inventory(ExportInventory *inventory, const char *source) {
    if (!inventory_directory(inventory, source, "", MAX_DEPTH + 1)) return false;
    if (inventory->count > 1) qsort(inventory->entries, inventory->count, sizeof *inventory->entries, export_path_order);
    for (size_t i = 1; i < inventory->count; ++i)
        if (!strcmp(inventory->entries[i - 1].relative, inventory->entries[i].relative)) return false;
    return true;
}

/* Relative paths retain UTF-8. Percent and control bytes are escaped so each
 * record stays on a single TSV line. */
enum { EXPORT_ROW_SIZE = PATH_SIZE * 3 + 64 };
static size_t export_row(const ExportEntry *entry, char row[EXPORT_ROW_SIZE]) {
    static const char hex[] = "0123456789ABCDEF";
    size_t used = (size_t)snprintf(row, EXPORT_ROW_SIZE, "%s\t%llu\t",
                                   entry->directory ? "dir" : "file", (unsigned long long)entry->size);
    for (const unsigned char *p = (const unsigned char *)entry->relative; *p; ++p) {
        if (*p == '%' || *p < 0x20 || *p == 0x7f) {
            row[used++] = '%';
            row[used++] = hex[*p >> 4];
            row[used++] = hex[*p & 15];
        } else row[used++] = (char)*p;
    }
    row[used++] = '\n';
    return used;
}

static bool report_rows(FILE *report, const ExportInventory *inventory, bool writing) {
    char row[EXPORT_ROW_SIZE] = "type\tbytes\tpath\n", actual[EXPORT_ROW_SIZE];
    size_t size = strlen(row);
    for (size_t i = 0; ; ++i) {
        if (writing ? fwrite(row, 1, size, report) != size :
            (fread(actual, 1, size, report) != size || memcmp(row, actual, size))) return false;
        if (i == inventory->count) break;
        size = export_row(&inventory->entries[i], row);
    }
    return writing || (fgetc(report) == EOF && !ferror(report));
}

static bool verify_export(const ExportInventory *inventory, const char *slot, const char *stage,
                          unsigned char *left, unsigned char *right) {
    ExportInventory staged = {0};
    bool matches = capture_export_inventory(&staged, stage) && inventory->count == staged.count;
    for (size_t i = 0; matches && i < staged.count; ++i) {
        const ExportEntry *a = &inventory->entries[i], *b = &staged.entries[i];
        matches = a->directory == b->directory && a->size == b->size && !strcmp(a->relative, b->relative);
    }
    free_export_inventory(&staged);
    if (!matches) return false;
    for (size_t i = 0; i < inventory->count; ++i) {
        const ExportEntry *e = &inventory->entries[i];
        char from[PATH_SIZE], to[PATH_SIZE];
        struct stat a, b;
        /* Relative paths in this list were captured from validated leaves. */
        if (snprintf(from, sizeof from, "%s/%s", slot, e->relative) >= (int)sizeof from ||
            snprintf(to, sizeof to, "%s/%s", stage, e->relative) >= (int)sizeof to ||
            lstat(from, &a) || lstat(to, &b)) return false;
        if (e->directory) {
            if (!S_ISDIR(a.st_mode) || !S_ISDIR(b.st_mode)) return false;
        } else if (!S_ISREG(a.st_mode) || !S_ISREG(b.st_mode) || a.st_size != e->size || b.st_size != e->size ||
                   !snapshot_same_file(from, to, left, right)) return false;
    }
    char path[PATH_SIZE];
    if (!join(path, stage, "BreRun-files.tsv")) return false;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return false;
    FILE *report = fdopen(fd, "wb");
    if (!report) { close(fd); return false; }
    bool ok = report_rows(report, inventory, true) && !fflush(report) && !fsync(fd);
    if (fclose(report)) ok = false;
    if (!ok || !(report = snapshot_open_read(path))) return false;
    ok = report_rows(report, inventory, false);
    return !fclose(report) && ok;
}
