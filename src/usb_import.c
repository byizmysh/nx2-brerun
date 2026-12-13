// SPDX-License-Identifier: GPL-2.0-or-later
#define _GNU_SOURCE
#include "usb_import.h"
#include "checked_file_io.h"
#include "nup_parts.h"
#include "mod_archive.h"
#include "layered/modimport.h"
#include "switch_archive.h"

enum { USB_DUMP_NONE, USB_DUMP_NUP, USB_DUMP_PFS, USB_DUMP_XCI };
#define FAT_PART_BYTES (UINT64_C(4000) * 1024 * 1024)

struct IzUsbDumpReader {
    const IzExternalSource *src;
    char folder[IZ_EXT_PATH], name[256];
    size_t base_length;
    unsigned width, first;
    uint64_t sizes[NUP_PART_LIMIT];
    char names[NUP_PART_LIMIT][256];
    NupParts parts;
    int read_error;
    bool (*cancel)(void *);
    IzUsbImportProgress progress;
    void *user;
};
typedef struct IzUsbDumpReader Dump;

static int dump_kind(const char *name, size_t *base_length) {
    if (!iz_external_component(name) || name[0] == '.' || name[0] == ' ') return USB_DUMP_NONE;
    size_t size = strlen(name);
    if (size > 4 && !strcasecmp(name + size - 4, ".nup")) {
        *base_length = size;
        return USB_DUMP_NUP;
    }
    const char *dot = strrchr(name, '.');
    if (dot && dot - name > 4 && !strncasecmp(dot - 4, ".nup", 4)) {
        const size_t width = strspn(dot + 1, "0123456789");
        if (width && width <= 3 && !dot[width + 1]) {
            *base_length = (size_t)(dot - name);
            return USB_DUMP_NUP;
        }
    }
    const IzArchiveKind kind = iz_archive_kind(name, base_length);
    if (kind == IZ_ARCHIVE_NONE) return USB_DUMP_NONE;
    return kind == IZ_ARCHIVE_XCI ? USB_DUMP_XCI : USB_DUMP_PFS;
}

bool iz_usb_dump_candidate(const char *name) {
    size_t base_length = 0;
    NupPartName part;
    return dump_kind(name, &base_length) && (!name[base_length] || nup_part_start(name, &part));
}

bool iz_usb_nup_candidate(const char *name) {
    size_t base_length = 0;
    return dump_kind(name, &base_length) == USB_DUMP_NUP && iz_usb_dump_candidate(name);
}

bool iz_usb_mod_candidate(const char *name) {
    if (!iz_external_component(name)) return false;
    const size_t size = strlen(name), suffix = iz_mod_archive_suffix(name);
    if (!suffix || size >= sizeof(((IzModArchive *)0)->name) || size - suffix > 91) return false;
    char stem[sizeof(((IzModArchive *)0)->name)];
    memcpy(stem, name, size - suffix);
    stem[size - suffix] = 0;
    return stem[0] != '.' && stem[0] != ' ' && stem[size - suffix - 1] != ' ' && iz_external_component(stem);
}

static bool stopped(const Dump *dump) {
    return dump->cancel && dump->cancel(dump->user);
}

static bool visit_dump_part(const char *name, bool directory, uint64_t size, void *ctx) {
    Dump *dump = ctx;
    if (stopped(dump)) return false;
    unsigned index = 0;
    if (dump->width) {
        if (strncasecmp(name, dump->name, dump->base_length) || name[dump->base_length] != '.') return true;
        const char *suffix = name + dump->base_length + 1;
        if (!strncasecmp(suffix, "part", 4)) suffix += 4;
        // Switch archives use the numeric index, including mixed .001/.02/.part3 sets.
        // Keep the existing fixed-width naming convention for NUP files.
        const size_t width = strspn(suffix, "0123456789");
        if (!width || width > 4 || suffix[width] ||
            (width != dump->width && !iz_archive_kind(dump->name, NULL))) return true;
        const unsigned part = (unsigned)strtoul(suffix, NULL, 10);
        if (part < dump->first || part - dump->first >= NUP_PART_LIMIT) {
            dump->read_error = EBADMSG;
            return false;
        }
        index = part - dump->first;
    } else if (strcmp(name, dump->name)) return true;

    if (directory || !size || dump->sizes[index] || strlen(name) >= sizeof dump->names[index]) {
        dump->read_error = EBADMSG;
        return false;
    }
    dump->sizes[index] = size;
    strcpy(dump->names[index], name);
    return true;
}

static bool read_part(void *ctx, unsigned part, uint64_t offset, void *data, size_t bytes) {
    Dump *dump = ctx;
    if (stopped(dump)) {
        dump->read_error = ECANCELED;
        return false;
    }
    char path[IZ_EXT_PATH];
    const int written = snprintf(path, sizeof path, "%s/%s", strcmp(dump->folder, "/") ? dump->folder : "",
                                 dump->names[part]);
    if (written < 0 || (size_t)written >= sizeof path) {
        dump->read_error = ENAMETOOLONG;
        return false;
    }
    dump->read_error = dump->src->read(dump->src->ctx, path, dump->sizes[part], offset, data, bytes);
    return dump->read_error == 0;
}

static int read_layout(Dump *dump, uint64_t selected_bytes) {
    const int result = dump->src->list(dump->src->ctx, dump->folder, visit_dump_part, dump);
    if (dump->read_error) return dump->read_error;
    if (result) return result;
    if (stopped(dump)) return ECANCELED;
    if (!dump->sizes[0] || (selected_bytes && dump->sizes[0] != selected_bytes) ||
        strcmp(dump->name, dump->names[0])) return ESTALE;
    for (unsigned i = 0; i < NUP_PART_LIMIT; ++i) {
        if (dump->sizes[i] && (i != dump->parts.count || !nup_parts_append(&dump->parts, dump->sizes[i])))
            return EBADMSG;
    }
    return 0;
}

static int validate_dump(Dump *dump, int kind) {
    const uint64_t size = nup_parts_size(&dump->parts);
    bool valid;
    if (kind == USB_DUMP_NUP) {
        Nup nup;
        NupSource source = {.read = nup_parts_read, .user = &dump->parts, .size = size};
        valid = nup_open(&nup, source, NULL) && nup_check_index(&nup, NULL);
        nup_close(&nup);
    } else if (kind == USB_DUMP_XCI) {
        valid = iz_archive_check_xci(nup_parts_read, &dump->parts, size);
    } else valid = iz_archive_check_pfs0(nup_parts_read, &dump->parts, size);
    return dump->read_error ? dump->read_error : valid ? 0 : EBADMSG;
}

static int import_parent(const char *path) {
    if (mkdir(path, 0777) && errno != EEXIST) return errno;
    struct stat status;
    if (lstat(path, &status)) return errno;
    return S_ISDIR(status.st_mode) ? 0 : ENOTDIR;
}

static bool output_part(char out[512], const char *dir, const char *base, bool split, unsigned index) {
    int length = split ? snprintf(out, 512, "%s/%s.%03u", dir, base, index + 1)
                       : snprintf(out, 512, "%s/%s", dir, base);
    return length >= 0 && length < 512;
}

static int copy_part(Dump *dump, const char *path, uint64_t start, uint64_t size, unsigned char *block,
                     unsigned char copied_hash[32]) {
    const int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return errno;
    FILE *out = fdopen(fd, "wb");
    if (!out) {
        const int error = errno;
        close(fd);
        return error;
    }
    Digest hash = {0};
    int error = digest_begin(&hash) ? 0 : ENOMEM;
    uint64_t copied = 0;
    while (!error && copied < size) {
        const size_t amount = size - copied < 256 * 1024 ? (size_t)(size - copied) : 256 * 1024;
        if (!nup_parts_read(&dump->parts, start + copied, block, amount)) error = dump->read_error ? dump->read_error : EIO;
        else if (fwrite(block, 1, amount, out) != amount) error = errno ? errno : EIO;
        else if (!digest_add(&hash, block, amount)) error = EIO;
        else {
            copied += amount;
            if (dump->progress) dump->progress(dump->user, start + copied, nup_parts_size(&dump->parts));
        }
    }
    if (!durable_file(out) && !error) error = errno ? errno : EIO;
    unsigned char expected[32], actual[32];
    if (error) digest_discard(&hash);
    else if (!digest_end(&hash, expected)) error = EIO;
    else if (!hash_file_interruptible(path, size, actual, dump->cancel, dump->user) ||
             memcmp(actual, expected, sizeof actual)) error = stopped(dump) ? ECANCELED : EIO;
    else if (copied_hash) memcpy(copied_hash, expected, sizeof expected);
    return error;
}

static int copy_dump(Dump *dump, const char *games_dir, int kind, char destination[512]) {
    const uint64_t size = nup_parts_size(&dump->parts);
    const bool split = size >= UINT64_C(1) << 32;
    const uint64_t step = split ? FAT_PART_BYTES : size;
    const uint64_t count = 1 + (size - 1) / step;
    if (count > NUP_PART_LIMIT) return EFBIG;

    char platform[512], pending[512], target[512], name[256];
    memcpy(name, dump->name, dump->base_length);
    name[dump->base_length] = 0;
    if (split && dump->base_length + 4 >= sizeof name) return ENAMETOOLONG;
    const int parent_len = snprintf(platform, sizeof platform, "%s/%s", games_dir,
                                    kind == USB_DUMP_NUP ? "Switch2" : "Switch1");
    if (parent_len < 0 || parent_len >= (int)sizeof platform) return ENAMETOOLONG;
    char title[256];
    const size_t title_size = dump->base_length - 4;
    memcpy(title, name, title_size);
    title[title_size] = 0;
    if (!iz_external_component(title)) return EINVAL;
    const int target_len = snprintf(target, sizeof target, "%s/%s", platform, title);
    if (target_len < 0 || target_len >= (int)sizeof target) return ENAMETOOLONG;
    const int pending_len = snprintf(pending, sizeof pending, "%s/.usb-copy-XXXXXX", platform);
    if (pending_len < 0 || pending_len >= (int)sizeof pending) return ENAMETOOLONG;

    int error = import_parent(games_dir);
    if (!error) error = import_parent(platform);
    if (error) return error;
    if (present(target)) return EEXIST;
    struct statvfs space;
    if (!statvfs(platform, &space) && space.f_frsize && (size - 1) / space.f_frsize >= space.f_bavail)
        return ENOSPC;
    if (!mkdtemp(pending)) return errno;

    unsigned char *block = malloc(256 * 1024);
    if (!block) error = ENOMEM;
    unsigned attempted = 0;
    for (uint64_t at = 0; !error && at < size;) {
        char path[512];
        if (!output_part(path, pending, name, split, attempted)) {
            error = ENAMETOOLONG;
            break;
        }
        const uint64_t amount = size - at < step ? size - at : step;
        ++attempted;
        error = copy_part(dump, path, at, amount, block, NULL);
        at += amount;
    }
    free(block);
    if (!error && stopped(dump)) error = ECANCELED;
    if (!error && !durable_directory(pending)) error = EIO;
    if (!error && stopped(dump)) error = ECANCELED;
    if (!error && !publish(pending, target, true)) error = errno == EEXIST ? EEXIST : EIO;
    if (!error) strcpy(destination, target);
    if (error) {
        for (unsigned i = 0; i < attempted; ++i) {
            char path[512];
            if (output_part(path, pending, name, split, i)) unlink(path);
        }
        rmdir(pending);
    }
    return error;
}

static Dump *create_dump(const IzExternalSource *src, const char *folder, const char *name,
                         bool (*cancel)(void *), void *ctx) {
    if (!src || !src->read || !src->list || !folder || strlen(folder) >= IZ_EXT_PATH) {
        errno = EINVAL;
        return NULL;
    }
    Dump *dump = calloc(1, sizeof *dump);
    if (!dump) return NULL;
    dump->src = src;
    dump->cancel = cancel;
    dump->user = ctx;
    strcpy(dump->folder, folder);
    strcpy(dump->name, name);
    dump->parts = (NupParts){.read = read_part, .user = dump};
    return dump;
}

static Dump *new_dump(const IzExternalSource *src, const char *folder, const char *name,
                      bool (*cancel)(void *), void *ctx, int *kind) {
    if (!iz_usb_dump_candidate(name)) { errno = EINVAL; return NULL; }
    Dump *dump = create_dump(src, folder, name, cancel, ctx);
    if (!dump) return NULL;
    *kind = dump_kind(name, &dump->base_length);
    if (name[dump->base_length]) {
        NupPartName names;
        if (!nup_part_start(name, &names)) {
            free(dump);
            errno = EINVAL;
            return NULL;
        }
        dump->width = (unsigned)names.width;
        dump->first = names.first;
    }
    return dump;
}

int iz_usb_nup_reader_open(const IzExternalSource *src, const char *path, bool (*cancel)(void *),
                           void *user, IzUsbDumpReader **reader, NupSource *source) {
    if (!reader || !source) return EINVAL;
    *reader = NULL;
    *source = (NupSource){0};
    if (!path || path[0] != '/' || strlen(path) >= IZ_EXT_PATH) return EINVAL;
    const char *leaf = strrchr(path, '/') + 1;
    if (!iz_usb_nup_candidate(leaf)) return EINVAL;
    char folder[IZ_EXT_PATH];
    const size_t len = leaf - path - 1;
    if (len) {
        memcpy(folder, path, len);
        folder[len] = 0;
    } else strcpy(folder, "/");
    int kind;
    Dump *dump = new_dump(src, folder, leaf, cancel, user, &kind);
    if (!dump) return errno;
    int result = read_layout(dump, 0);
    if (result) {
        free(dump);
        return result;
    }
    *reader = dump;
    *source = (NupSource){.read = nup_parts_read, .user = &dump->parts, .size = nup_parts_size(&dump->parts)};
    return 0;
}

void iz_usb_nup_reader_close(IzUsbDumpReader *reader) { free(reader); }

int iz_usb_import_dump(const IzExternalSource *src, const char *folder, const char *name, uint64_t selected_bytes,
                       const char *games_dir, bool (*cancel)(void *), IzUsbImportProgress progress,
                       void *ctx, char destination[512]) {
    if (!destination) return EINVAL;
    destination[0] = 0;
    if (!games_dir || !selected_bytes) return EINVAL;
    int kind;
    Dump *dump = new_dump(src, folder, name, cancel, ctx, &kind);
    if (!dump) return errno;
    dump->progress = progress;
    int error = read_layout(dump, selected_bytes);
    if (!error) error = validate_dump(dump, kind);
    if (!error) error = copy_dump(dump, games_dir, kind, destination);
    free(dump);
    return error;
}

int iz_usb_copy_mod_archive(const IzExternalSource *src, const char *folder, const char *name, uint64_t selected_bytes,
                            const char *data, bool (*cancel)(void *), IzUsbImportProgress progress, void *ctx) {
    if (!iz_usb_mod_candidate(name) || !data || !*data) return EINVAL;
    char downloads[512], pending[512], target[512];
    const int root_len = snprintf(downloads, sizeof downloads, "%s/downloads", data);
    if (root_len < 0 || root_len >= (int)sizeof downloads ||
        snprintf(pending, sizeof pending, "%s/.brerun-usb-mod-copy", downloads) >= (int)sizeof pending ||
        snprintf(target, sizeof target, "%s/%s", downloads, name) >= (int)sizeof target) return ENAMETOOLONG;

    Dump *dump = create_dump(src, folder, name, cancel, ctx);
    if (!dump) return errno;
    dump->progress = progress;
    int error = read_layout(dump, selected_bytes);
    const uint64_t size = nup_parts_size(&dump->parts);
    const bool seven = iz_mod_archive_suffix(name) == 3;
    unsigned char header[6];
    const size_t header_size = seven ? 6 : 4;
    if (!error && (size < header_size || !nup_parts_read(&dump->parts, 0, header, header_size) ||
        memcmp(header, seven ? "7z\xBC\xAF\x27\x1C" : "PK\x03\x04", header_size)))
        error = dump->read_error ? dump->read_error : EBADMSG;
    if (!error) error = import_parent(downloads);
    // There is one USB import worker. Remove its incomplete copy from an earlier run.
    if (!error && unlink(pending) && errno != ENOENT) error = errno;
    struct statvfs space;
    if (!error && !statvfs(downloads, &space) && space.f_frsize && (size - 1) / space.f_frsize >= space.f_bavail)
        error = ENOSPC;
    unsigned char *block = error ? NULL : malloc(256 * 1024);
    if (!error && !block) error = ENOMEM;
    if (block) {
        unsigned char copied_hash[32], existing_hash[32];
        error = copy_part(dump, pending, 0, size, block, copied_hash);
        if (!error && stopped(dump)) error = ECANCELED;
        if (!error && !publish(pending, target, false)) {
            error = errno ? errno : EIO;
            if (error == EEXIST && hash_file_interruptible(target, size, existing_hash, cancel, ctx) &&
                !memcmp(copied_hash, existing_hash, sizeof copied_hash)) error = 0;
            if (error == EEXIST && stopped(dump)) error = ECANCELED;
        }
        unlink(pending);
        if (!error && !durable_directory(downloads)) error = EIO;
    }
    free(block);
    free(dump);
    return error;
}
