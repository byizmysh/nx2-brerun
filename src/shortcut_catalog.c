#define _POSIX_C_SOURCE 200809L
#include "shortcut_catalog.h"
#include "install_layout.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef IZ_SHORTCUT_ROOT
#define IZ_SHORTCUT_ROOT IZ_SHARED_DATA
#endif
#define EXPORT IZ_SHORTCUT_ROOT "/shortcuts/v1"
#define MANIFEST EXPORT "/catalog.brc"
#define PREVIOUS MANIFEST ".previous"
#define TEMPORARY MANIFEST ".tmp"

_Static_assert(sizeof(IzShortcut) == 256, "Public shortcut record size");
_Static_assert(sizeof(IzShortcutDetail) == 1600, "Public shortcut detail size");
static const unsigned char magic[8] = {'B','R','S','C','A','T','1','\n'};

static bool hex(const char *text, size_t count) {
    for (size_t i = 0; i < count; ++i)
        if (!text[i] || !strchr("0123456789abcdef", text[i])) return false;
    return text[count] == '\0';
}

bool iz_shortcut_id(const char *id) { return id && hex(id, IZ_SHORTCUT_ID_SIZE - 1); }

static bool clean(const char *text, size_t capacity, bool empty) {
    const size_t length = strnlen(text, capacity);
    if (length == capacity || (!empty && !length)) return false;
    const char *end = text + length;
    for (; text < end; ++text)
        if ((unsigned char)*text < 32 || (unsigned char)*text == 127) return false;
    return true;
}

bool iz_shortcut_valid(const IzShortcut *e) {
    const unsigned char zero[sizeof e->reserved] = {0};
    return iz_shortcut_id(e->id) && hex(e->title_id, 16) && hex(e->revision, 32) &&
        (!e->icon[0] || hex(e->icon, 16)) && clean(e->title, sizeof e->title, false) &&
        clean(e->version, sizeof e->version, true) && clean(e->confirmed, sizeof e->confirmed, true) &&
        e->platform >= 1 && e->platform <= 3 && e->available <= 1 && !memcmp(e->reserved, zero, sizeof zero);
}

static uint64_t number(const unsigned char *p, unsigned bytes) {
    uint64_t value = 0;
    for (unsigned i = 0; i < bytes; ++i) value |= (uint64_t)p[i] << (8 * i);
    return value;
}

static void put(unsigned char *p, uint64_t value, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) p[i] = (unsigned char)(value >> (8 * i));
}

static bool directory(const char *path, bool create) {
    struct stat st;
    if (!lstat(path, &st)) {
        if (S_ISDIR(st.st_mode)) return true;
        errno = ENOTDIR;
        return false;
    }
    return create && errno == ENOENT && !mkdir(path, 0777);
}

static bool export_dir(bool create) {
    return directory(IZ_SHORTCUT_ROOT, create) && directory(IZ_SHORTCUT_ROOT "/shortcuts", create) && directory(EXPORT, create);
}

static FILE *open_regular(const char *path) {
    struct stat st;
    if (lstat(path, &st)) return NULL;
    if (!S_ISREG(st.st_mode)) { errno = EINVAL; return NULL; }
    return fopen(path, "rb");
}

int iz_shortcuts_read(IzShortcuts *out) {
    *out = (IzShortcuts){0};
    if (!export_dir(false)) return errno == ENOENT ? IZ_SHORTCUT_MISSING : IZ_SHORTCUT_INVALID;
    FILE *file = open_regular(MANIFEST);
    if (!file && errno == ENOENT) {
        file = open_regular(PREVIOUS);
        if (!file && errno == ENOENT) file = open_regular(MANIFEST); // A publish may have just finished.
    }
    if (!file) return errno == ENOENT ? IZ_SHORTCUT_MISSING : IZ_SHORTCUT_INVALID;
    unsigned char h[48];
    bool ok = fread(h, 1, sizeof h, file) == sizeof h && !memcmp(h, magic, sizeof magic) &&
        number(h + 8, 4) == 1 && number(h + 12, 4) == 3 && number(h + 16, 8) &&
        clean((const char *)h + 24, 16, false) && number(h + 40, 4) <= IZ_SHORTCUT_LIMIT && !number(h + 44, 4);
    if (ok) {
        out->generation = number(h + 16, 8);
        memcpy(out->provider, h + 24, sizeof out->provider);
        out->count = (size_t)number(h + 40, 4);
        ok = fread(out->entries, sizeof out->entries[0], out->count, file) == out->count &&
            fgetc(file) == EOF && !ferror(file);
        for (size_t i = 0; ok && i < out->count; ++i) {
            ok = iz_shortcut_valid(&out->entries[i]);
            for (size_t j = 0; ok && j < i; ++j) ok = strcmp(out->entries[i].id, out->entries[j].id) != 0;
        }
    }
    if (fclose(file)) ok = false;
    if (!ok) out->count = 0;
    return ok ? IZ_SHORTCUT_READY : IZ_SHORTCUT_INVALID;
}

static bool flush_close(FILE *file, bool ok) {
    if (ok) ok = !fflush(file) && !fsync(fileno(file));
    return !fclose(file) && ok;
}

bool iz_shortcuts_publish(IzShortcuts *catalog, const char *provider) {
    if (!export_dir(true) || !clean(provider, 16, false) || catalog->count > IZ_SHORTCUT_LIMIT ||
        catalog->generation == UINT64_MAX) return false;
    for (size_t i = 0; i < catalog->count; ++i) {
        if (!iz_shortcut_valid(&catalog->entries[i])) return false;
        for (size_t j = 0; j < i; ++j)
            if (!strcmp(catalog->entries[i].id, catalog->entries[j].id)) return false;
    }
    struct stat st;
    const bool active = !lstat(MANIFEST, &st);
    if (active ? !S_ISREG(st.st_mode) : errno != ENOENT) return false;
    if (unlink(TEMPORARY) && errno != ENOENT) return false;
    FILE *file = fopen(TEMPORARY, "wbx");
    if (!file) return false;
    unsigned char h[48] = {0};
    memcpy(h, magic, sizeof magic);
    put(h + 8, 1, 4);
    put(h + 12, 3, 4);
    put(h + 16, catalog->generation + 1, 8);
    memcpy(h + 24, provider, strlen(provider));
    put(h + 40, catalog->count, 4);
    bool ok = flush_close(file, fwrite(h, 1, sizeof h, file) == sizeof h &&
        fwrite(catalog->entries, sizeof catalog->entries[0], catalog->count, file) == catalog->count);
    bool moved = false;
    if (ok && active) {
        moved = (!unlink(PREVIOUS) || errno == ENOENT) && !rename(MANIFEST, PREVIOUS);
        ok = moved;
    }
    if (ok) ok = !rename(TEMPORARY, MANIFEST);
    if (!ok) {
        if (moved) rename(PREVIOUS, MANIFEST);
        unlink(TEMPORARY);
        return false;
    }
    ++catalog->generation;
    strcpy(catalog->provider, provider);
    return true;
}

IzShortcut *iz_shortcut_find(IzShortcuts *catalog, const char *id) {
    for (size_t i = 0; i < catalog->count; ++i)
        if (!strcmp(catalog->entries[i].id, id)) return &catalog->entries[i];
    return NULL;
}

static bool detail_path(char path[256], const char *id, bool create) {
    if (!iz_shortcut_id(id) || !export_dir(create) || !directory(EXPORT "/details", create)) return false;
    int n = snprintf(path, 256, EXPORT "/details/%s.brd", id);
    return n > 0 && n < 244;
}

void iz_shortcut_detail_remove(const char *id) {
    char path[256], old[268];
    if (!detail_path(path, id, false)) return;
    snprintf(old, sizeof old, "%s.previous", path);
    unlink(old);
    unlink(path);
}

bool iz_shortcut_detail_write(IzShortcutDetail *d) {
    char path[256], stage[268], old[268];
    if (!d || !hex(d->revision, 32) || !hex(d->title_id, 16) || !clean(d->provider, 16, false) ||
        !detail_path(path, d->id, true)) return false;
    memcpy(d->magic, "BRSCARD1", 8);
    uint64_t hash = UINT64_C(14695981039346656037);
    const unsigned char *p = (const unsigned char *)d;
    for (size_t i = 0; i < offsetof(IzShortcutDetail, checksum); ++i)
        hash = (hash ^ p[i]) * UINT64_C(1099511628211);
    put(d->checksum, hash, 8);
    FILE *f = open_regular(path);
    const bool active = f != NULL;
    if (f) {
        IzShortcutDetail previous;
        const bool same = fread(&previous, 1, sizeof previous, f) == sizeof previous &&
            fgetc(f) == EOF && !memcmp(&previous, d, sizeof previous);
        const bool failed = ferror(f);
        if (fclose(f) || failed) return false;
        if (same) return true;
    } else if (errno != ENOENT) return false;
    snprintf(stage, sizeof stage, "%s.tmp", path);
    snprintf(old, sizeof old, "%s.previous", path);
    if (unlink(stage) && errno != ENOENT) return false;
    f = fopen(stage, "wbx");
    if (!f) return false;
    bool ok = flush_close(f, fwrite(d, 1, sizeof *d, f) == sizeof *d);
    bool moved = false;
    if (ok && active) {
        moved = (!unlink(old) || errno == ENOENT) && !rename(path, old);
        ok = moved;
    }
    if (ok) ok = !rename(stage, path);
    if (!ok) {
        if (moved) rename(old, path);
        unlink(stage);
    }
    return ok;
}

static void icon_tag(const unsigned char *rgba, char tag[17]) {
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < IZ_SHORTCUT_ICON_BYTES; ++i) hash = (hash ^ rgba[i]) * UINT64_C(1099511628211);
    snprintf(tag, 17, "%016" PRIx64, hash);
}

bool iz_shortcut_read_icon(const IzShortcut *entry, unsigned char rgba[IZ_SHORTCUT_ICON_BYTES]) {
    if (!iz_shortcut_id(entry->id) || !hex(entry->icon, 16) ||
        !export_dir(false) || !directory(EXPORT "/icons", false)) return false;
    char tag[17], path[256];
    snprintf(path, sizeof path, EXPORT "/icons/%s-%s.rgba", entry->id, entry->icon);
    FILE *file = open_regular(path);
    if (!file) return false;
    const bool ok = fread(rgba, 1, IZ_SHORTCUT_ICON_BYTES, file) == IZ_SHORTCUT_ICON_BYTES &&
        fgetc(file) == EOF && !ferror(file);
    if (fclose(file) || !ok) return false;
    icon_tag(rgba, tag);
    return !strcmp(tag, entry->icon);
}

bool iz_shortcut_icon(IzShortcut *entry, const unsigned char *rgba) {
    if (!iz_shortcut_id(entry->id) || !export_dir(true) || !directory(EXPORT "/icons", true)) return false;
    char tag[17], path[256];
    icon_tag(rgba, tag);
    snprintf(path, sizeof path, EXPORT "/icons/%s-%s.rgba", entry->id, tag);
    FILE *file = open_regular(path);
    const bool repair = file != NULL;
    if (file) {
        unsigned char block[1024];
        bool ok = true;
        for (size_t i = 0; ok && i < IZ_SHORTCUT_ICON_BYTES; i += sizeof block)
            ok = fread(block, 1, sizeof block, file) == sizeof block && !memcmp(block, rgba + i, sizeof block);
        ok = ok && fgetc(file) == EOF;
        const bool failed = ferror(file);
        if (fclose(file) || failed) return false;
        if (ok) {
            strcpy(entry->icon, tag);
            return true;
        }
    } else if (errno != ENOENT) return false;
    // A truncated or corrupt derived icon must not permanently block a pin.
    // Finish writing its replacement before dropping the unreadable copy.
    {
        char stage[sizeof path + 4];
        snprintf(stage, sizeof stage, "%s.tmp", path);
        if (unlink(stage) && errno != ENOENT) return false;
        file = fopen(stage, "wbx");
        if (!file) return false;
        if (!flush_close(file, fwrite(rgba, 1, IZ_SHORTCUT_ICON_BYTES, file) == IZ_SHORTCUT_ICON_BYTES) ||
            (repair && unlink(path)) || rename(stage, path)) {
            unlink(stage);
            return false;
        }
    }
    strcpy(entry->icon, tag);
    return true;
}

#include "shortcut_pins.inc"
