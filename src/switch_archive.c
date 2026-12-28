#include "switch_archive_internal.h"
#include "archive_tag.h"
#include "sd_image_name.h"
#include "nup.h"
#include "switch1/archive_preview.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* A card dump contains a root HFS0 and a secure HFS0. Check their complete
   tables against the complete archive. */
static bool check_hfs0(NupRead read, void *ctx, uint64_t size, uint64_t base, uint64_t span,
                       IzArchiveVisitor visit, void *target) {
    unsigned char head[16];
    if (!iz_span(base, span, size) || span < sizeof head ||
        !read(ctx, base, head, sizeof head) || memcmp(head, "HFS0", 4)) return false;
    const uint32_t count = iz_le32(head + 4), strings = iz_le32(head + 8);
    if (!count || count > 4096 || !strings || strings > (1u << 20)) return false;
    const size_t entries = (size_t)count * 0x40, table_size = entries + strings;
    if (!iz_span(sizeof head, table_size, span)) return false;
    const uint64_t data = base + sizeof head + table_size;
    unsigned char *table = malloc(table_size);
    if (!table) { errno = ENOMEM; return false; }
    bool ok = read(ctx, base + sizeof head, table, table_size);
    for (uint32_t i = 0; ok && i < count; ++i) {
        const unsigned char *entry = table + (size_t)i * 0x40;
        const uint32_t name_offset = iz_le32(entry + 16);
        const uint64_t offset = iz_le64(entry), length = iz_le64(entry + 8);
        if (name_offset >= strings) { ok = false; break; }
        const char *name = (const char *)table + entries + name_offset;
        const size_t available = strings - name_offset;
        ok = *name && memchr(name, 0, available < 256 ? available : 256) &&
            iz_span(offset, length, span - sizeof head - table_size) &&
            (!visit || visit(target, name, data + offset, length));
    }
    free(table);
    return ok;
}

typedef struct { uint64_t offset, size; } SecurePartition;

static bool find_secure(void *ctx, const char *name, uint64_t offset, uint64_t size) {
    SecurePartition *secure = ctx;
    if (strcmp(name, "secure")) return true;
    if (secure->size || !size) return false;
    *secure = (SecurePartition){offset, size};
    return true;
}

bool iz_archive_parse_xci(NupRead read, void *ctx, uint64_t size, IzArchiveVisitor visit, void *target) {
    unsigned char head[IZ_XCI_HEADER_BYTES - IZ_XCI_HEAD_OFFSET];
    uint64_t start = 0;
    if (!read || size < IZ_XCI_HEADER_BYTES || !read(ctx, IZ_XCI_HEAD_OFFSET, head, sizeof head)) return false;
    if (memcmp(head, "HEAD", 4)) {
        start = IZ_XCI_PREFIX_BYTES;
        if (size < start + IZ_XCI_HEADER_BYTES || !read(ctx, start + IZ_XCI_HEAD_OFFSET, head, sizeof head) ||
            memcmp(head, "HEAD", 4)) return false;
    }
    const uint64_t relative = iz_le64(head + 0x30);
    if (relative < IZ_XCI_HEADER_BYTES || relative >= size - start) return false;
    const uint64_t root = start + relative;
    SecurePartition secure = {0};
    return check_hfs0(read, ctx, size, root, size - root, find_secure, &secure) &&
        secure.size && check_hfs0(read, ctx, size, secure.offset, secure.size, visit, target);
}

bool iz_archive_check_xci(NupRead read, void *ctx, uint64_t size) {
    return iz_archive_parse_xci(read, ctx, size, NULL, NULL);
}

bool iz_archive_visit_xci(IzSwitchArchive *archive, IzArchiveVisitor visit, void *ctx) {
    return archive && iz_archive_parse_xci(nup_parts_read, &archive->parts, iz_archive_size(archive), visit, ctx);
}

// Read the initial code word without loading the complete NSO into memory.
int64_t iz_switch_main_word(FILE *file, uint64_t size) {
    uint8_t header[0x100];
    if (size < sizeof header || fread(header, 1, sizeof header, file) != sizeof header ||
        memcmp(header, "NSO0", 4) != 0) {
        return -1;
    }
    const uint32_t flags = iz_le32(header + 0x0C);
    const uint32_t off = iz_le32(header + 0x10), packed = iz_le32(header + 0x60);
    uint8_t word[4];
    if (off < sizeof header || off + (uint64_t)packed > size || packed < sizeof word ||
        fseeko(file, off, SEEK_SET) || fread(word, 1, sizeof word, file) != sizeof word) {
        return -1;
    }
    if (!(flags & 1)) return iz_le32(word);
    if ((flags & 0x80) && memcmp(word, "ZBIC", 4) == 0) return 1;

    // LZ4: the first sequence begins with its literals, the image's first bytes
    const uint8_t lit = word[0] >> 4;
    uint64_t at = 1;
    if (lit < sizeof word || fseeko(file, (uint64_t)off + at, SEEK_SET)) return -1;
    if (lit == 15) {
        int b;
        do {
            if (at >= packed || (b = fgetc(file)) == EOF) return -1;
            ++at;
        } while (b == 255);
    }
    return at + sizeof word <= packed && fread(word, 1, sizeof word, file) == sizeof word ? iz_le32(word) : -1ll;
}

static IzArchiveKind extension(const char *dot) {
    if (!strncasecmp(dot, ".nsz", 4)) return IZ_ARCHIVE_NSZ;
    if (!strncasecmp(dot, ".nsp", 4)) return IZ_ARCHIVE_NSP;
    if (!strncasecmp(dot, ".xci", 4)) return IZ_ARCHIVE_XCI;
    return IZ_ARCHIVE_NONE;
}

IzArchiveKind iz_archive_kind(const char *path, size_t *name_length) {
    const char *leaf = strrchr(path, '/');
    leaf = leaf ? leaf + 1 : path;
    const char *dot = strrchr(leaf, '.');
    if (!dot || dot == leaf) return IZ_ARCHIVE_NONE;
    const size_t tail = strlen(dot);
    if (tail == 4 && extension(dot)) {
        if (name_length) *name_length = (size_t)(dot - path) + 4;
        return extension(dot);
    }
    if (dot - leaf <= 4) return IZ_ARCHIVE_NONE;
    const char *digits = dot + 1;
    if (!strncasecmp(digits, "part", 4)) digits += 4;
    const size_t width = strspn(digits, "0123456789");
    if (!width || width > 4 || digits[width]) return IZ_ARCHIVE_NONE;
    if (name_length) *name_length = (size_t)(dot - path);
    return extension(dot - 4);
}

bool iz_archive_first(const char *path) {
    size_t length;
    NupPartName part;
    return iz_archive_kind(path, &length) && (!path[length] || nup_part_start(path, &part));
}

static DIR *parent_directory(const char *path, const char **leaf) {
    char parent[IZ_ARCHIVE_PATH_CAP];
    const char *slash = strrchr(path, '/');
    *leaf = slash ? slash + 1 : path;
    const size_t length = slash ? (size_t)(slash - path) + 1 : 0;
    if (!length) return opendir(".");
    if (length >= sizeof parent) { errno = ENAMETOOLONG; return NULL; }
    memcpy(parent, path, length);
    parent[length] = 0;
    return opendir(parent);
}

static int find_numbered_parts(const char *name, char path[IZ_ARCHIVE_PATH_CAP]) {
    const char *leaf;
    DIR *dir = parent_directory(name, &leaf);
    if (!dir) return errno == ENOENT ? 0 : -1;
    const size_t length = strlen(leaf);
    unsigned first = 2;
    bool has_parts = false;
    int failed = 0;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { failed = errno; break; }
        size_t base;
        if (!iz_archive_kind(entry->d_name, &base) || base != length || !entry->d_name[base] ||
            strncasecmp(entry->d_name, leaf, length)) continue;
        has_parts = true;
        NupPartName part;
        if (!nup_part_start(entry->d_name, &part) || part.first > first) continue;
        const int prefix = (int)(leaf - name);
        if (part.first == first && strcmp(entry->d_name, path + prefix) >= 0) continue;
        const int n = snprintf(path, IZ_ARCHIVE_PATH_CAP, "%.*s%s", prefix, name, entry->d_name);
        if (n < 0 || n >= IZ_ARCHIVE_PATH_CAP) { failed = ENAMETOOLONG; break; }
        first = part.first;
    }
    closedir(dir);
    if (failed || (has_parts && !path[0])) {
        path[0] = 0;
        errno = failed ? failed : EINVAL;
        return -1;
    }
    return *path ? 1 : 0;
}

int iz_archive_find(const char *name, char path[IZ_ARCHIVE_PATH_CAP]) {
    path[0] = 0;
    if (strlen(name) >= IZ_ARCHIVE_PATH_CAP) { errno = ENAMETOOLONG; return -1; }
    struct stat st;
    if (stat(name, &st)) return errno == ENOENT ? find_numbered_parts(name, path) : -1;
    if (S_ISREG(st.st_mode)) {
        strcpy(path, name);
        return 1;
    }
    if (!S_ISDIR(st.st_mode)) return -1;
    const char *leaf = strrchr(name, '/');
    char inside[IZ_ARCHIVE_PATH_CAP];
    const int n = snprintf(inside, sizeof inside, "%s/%s", name, leaf ? leaf + 1 : name);
    if (n < 0 || (size_t)n >= sizeof inside) return -1;
    return find_numbered_parts(inside, path) == 1 ? 1 : -1;
}

#include "switch_update_selection.inc"

static int archive_find_update_suffix(const char *source, const char *suffix, char path[IZ_ARCHIVE_PATH_CAP]) {
    size_t base;
    if (!iz_archive_kind(source, &base) || base >= IZ_ARCHIVE_PATH_CAP) return -1;
    char name[IZ_ARCHIVE_PATH_CAP];
    const int n = snprintf(name, sizeof name, "%.*s%s", (int)base, source, suffix);
    if (n < 0 || (size_t)n >= sizeof name) return -1;
    const int found = iz_archive_find(name, path);
    if (found || !source[base]) return found;
    /* A browser-split dump lives in a folder named after the complete file.
       Its update can be beside that folder as a whole file or another split dump. */
    const char *slash = strrchr(source, '/');
    if (!slash) return 0;
    const char *folder = slash;
    while (folder > source && folder[-1] != '/') --folder;
    const size_t leaf_length = base - (size_t)(slash + 1 - source);
    if ((size_t)(slash - folder) != leaf_length || strncasecmp(folder, slash + 1, leaf_length)) return 0;
    const int sibling = snprintf(name, sizeof name, "%.*s%.*s%s", (int)(folder - source), source,
                                 (int)leaf_length, slash + 1, suffix);
    return sibling < 0 || (size_t)sibling >= sizeof name ? -1 : iz_archive_find(name, path);
}

#include "switch_update_discovery.inc"

bool iz_archive_check_pfs0(bool (*read)(void *, uint64_t, void *, size_t), void *context, uint64_t size) {
    unsigned char head[16];
    if (size < sizeof head || !read(context, 0, head, sizeof head) || memcmp(head, "PFS0", 4)) return false;
    const uint32_t count = iz_le32(head + 4), strings = iz_le32(head + 8);
    if (!count || count > 4096 || !strings || strings > (1u << 20)) return false;
    const size_t entries = (size_t)count * 24, table_size = entries + strings;
    const uint64_t data = sizeof head + table_size;
    if (data > size) return false;
    unsigned char *table = malloc(table_size);
    if (!table) { errno = ENOMEM; return false; }
    bool ok = read(context, sizeof head, table, table_size);
    for (uint32_t i = 0; ok && i < count; ++i) {
        const unsigned char *entry = table + (size_t)i * 24;
        const uint32_t name = iz_le32(entry + 16);
        ok = name < strings && table[entries + name] &&
            memchr(table + entries + name, 0, strings - name) &&
            iz_span(iz_le64(entry), iz_le64(entry + 8), size - data);
    }
    free(table);
    return ok;
}

bool iz_switch_save_allocation_read(const char *folder, uint64_t *size, uint64_t *journal) {
    char path[IZ_ARCHIVE_PATH_CAP];
    const int n = snprintf(path, sizeof path, "%s/" IZ_SWITCH_SAVE_ALLOCATION_FILE, folder);
    if (n < 0 || (size_t)n >= sizeof path) return false;
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    uint64_t allocation[2];
    const bool valid = fread(allocation, sizeof allocation, 1, file) == 1 && fgetc(file) == EOF && !ferror(file) &&
        (allocation[0] || allocation[1]) && allocation[0] <= INT64_MAX - 0x3fff && allocation[1] <= INT64_MAX - 0x3fff;
    fclose(file);
    if (!valid) return false;
    *size = allocation[0];
    *journal = allocation[1];
    return true;
}

void iz_switch_save_allocation_cache(const char *folder, uint64_t size, uint64_t journal) {
    if (!size && !journal) return;
    char path[IZ_ARCHIVE_PATH_CAP], pending[IZ_ARCHIVE_PATH_CAP];
    const int n = snprintf(path, sizeof path, "%s/" IZ_SWITCH_SAVE_ALLOCATION_FILE, folder);
    const int p = snprintf(pending, sizeof pending, "%s/.save-allocation.tmp", folder);
    if (n < 0 || p < 0 || (size_t)n >= sizeof path || (size_t)p >= sizeof pending) return;
    FILE *file = fopen(pending, "wb");
    if (!file) return;
    const uint64_t allocation[] = {size, journal};
    const bool written = fwrite(allocation, sizeof allocation, 1, file) == 1;
    if (fclose(file) || !written || rename(pending, path)) remove(pending);
}

static bool read_part(void *context, unsigned index, uint64_t offset, void *data, size_t bytes) {
    IzSwitchArchive *archive = context;
    if (!archive->file || archive->active != index) {
        iz_archive_close(archive);
        char name[IZ_ARCHIVE_PATH_CAP];
        const char *path = archive->path;
        if (index) {
            const int length = snprintf(name, sizeof name, "%.*s%s", (int)archive->base_length,
                                        path, archive->suffixes[index]);
            if (length < 0 || (size_t)length >= sizeof name) return false;
            path = name;
        }
        int flags = O_RDONLY;
#ifdef O_NOFOLLOW
        flags |= O_NOFOLLOW;
#endif
        const int fd = open(path, flags);
        archive->file = fd >= 0 ? fdopen(fd, "rb") : NULL;
        if (!archive->file && fd >= 0) close(fd);
        if (!archive->file) return false;
        archive->active = index;
    }
    return !fseeko(archive->file, (off_t)offset, SEEK_SET) && fread(data, 1, bytes, archive->file) == bytes;
}

static bool scan_numbered_parts(IzSwitchArchive *archive) {
    const char *leaf;
    DIR *dir = parent_directory(archive->path, &leaf);
    if (!dir) return false;
    const size_t prefix = archive->base_length - (size_t)(leaf - archive->path);
    unsigned last = 0;
    int failure = 0;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) { failure = errno; break; }
        const char *name = entry->d_name;
        size_t base;
        if (iz_archive_kind(name, &base) == IZ_ARCHIVE_NONE || base != prefix || !name[base] ||
            strncmp(name, leaf, prefix)) continue;
        const char *suffix = name + prefix;
        const char *digits = suffix + 1;
        if (!strncasecmp(digits, "part", 4)) digits += 4;
        unsigned number = 0;
        for (const char *p = digits; *p; ++p) number = number * 10 + (unsigned)(*p - '0');
        if (number < archive->naming.first || number - archive->naming.first >= NUP_PART_LIMIT) {
            failure = EINVAL;
            break;
        }
        const unsigned index = number - archive->naming.first;
        if (archive->suffixes[index][0]) { failure = EINVAL; break; }
        strcpy(archive->suffixes[index], suffix);
        if (index > last) last = index;
    }
    closedir(dir);
    if (!failure && (strcmp(archive->path + archive->base_length, archive->suffixes[0]) ||
                     last + 1 > archive->naming.limit - archive->naming.first)) failure = EINVAL;
    for (unsigned i = 0; !failure && i <= last; ++i) {
        if (!archive->suffixes[i][0]) failure = EINVAL;
    }
    archive->parts.count = failure ? 0 : last + 1;
    errno = failure;
    return failure == 0;
}

// A separate entry point keeps the Switch 1 archive classifier strict. Match
// NUP filenames exactly as the game reader does, including alphabetic splits.
static bool scan_nup_parts(IzSwitchArchive *archive) {
    const char *leaf;
    DIR *dir = parent_directory(archive->path, &leaf);
    if (!dir) return false;
    const size_t folder = leaf - archive->path;
    const size_t prefix = archive->base_length - folder;
    const NupPartName *n = &archive->naming;
    unsigned count = 0;
    bool ok = true;
    while (ok) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) ok = false; break; }
        const char *name = entry->d_name;
        if (strncmp(name, leaf, prefix)) continue;
        const char *suffix = name + prefix;
        const char *after = leaf + prefix + n->width;
        size_t digits = strlen(suffix);
        if (digits <= strlen(after)) continue;
        digits -= strlen(after);
        if (strcmp(suffix+digits, after) || digits > 4) continue;
        unsigned value = 0;
        size_t pos = 0;
        for (; pos < digits; ++pos) {
            unsigned char c = suffix[pos];
            if (n->alphabetic) {
                if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
                if (c < 'a' || c > 'z') break;
                value = value * 26 + c - 'a';
            } else {
                if (c < '0' || c > '9') break;
                value = value * 10 + c - '0';
            }
        }
        if (pos != digits) continue;
        if (value < n->first || value-n->first >= NUP_PART_LIMIT) { ok=false; break; }
        unsigned index = value - n->first;
        char expected[IZ_ARCHIVE_PATH_CAP];
        if (!nup_part_path(archive->path,n,index,expected,sizeof expected) || strcmp(name,expected+folder) ||
            strlen(suffix) >= sizeof archive->suffixes[0] || archive->suffixes[index][0]) { ok=false; break; }
        strcpy(archive->suffixes[index],suffix);
        if (index >= count) count = index + 1;
    }
    if (closedir(dir) || !ok || count < 2) return false;
    for (unsigned i=0; i<count; ++i) if (!archive->suffixes[i][0]) return false;
    archive->parts.count=count;
    return true;
}

static bool open_image(IzSwitchArchive *archive, const char *path, bool allow_nup) {
    *archive = (IzSwitchArchive){0};
    size_t length;
    if (strlen(path) >= sizeof archive->path) { errno = ENAMETOOLONG; return false; }
    const char *last_slash = strrchr(path, '/');
    if (last_slash) {
        const char *before = last_slash;
        while (before > path && before[-1] != '/') --before;
        const size_t parent_length = (size_t)(last_slash - before);
        static const char pending[] = ".brerun-pending";
        if (parent_length >= sizeof pending - 1 &&
            !memcmp(last_slash - (sizeof pending - 1), pending, sizeof pending - 1)) {
            errno = EBUSY;
            return false;
        }
    }
    const bool named = iz_archive_kind(path, &length) != IZ_ARCHIVE_NONE;
    const bool nup = allow_nup && !named && iz_sd_nup_stem(path, true);
    const bool split = nup || (named && path[length]);
    if ((!named && !nup) || (split && !nup_part_start(path, &archive->naming))) { errno = EINVAL; return false; }
    if (nup) length = archive->naming.offset;
    strcpy(archive->path, path);
    archive->base_length = length;
    archive->parts.read = read_part;
    archive->parts.user = archive;
    archive->stamp = UINT64_C(14695981039346656037);
    if (split && !(nup ? scan_nup_parts(archive) : scan_numbered_parts(archive))) return false;
    const unsigned count = split ? archive->parts.count : 1;
    archive->parts.count = 0;
    char part_path[IZ_ARCHIVE_PATH_CAP];
    for (unsigned index = 0; index < count; ++index) {
        const int length = split ? snprintf(part_path, sizeof part_path, "%.*s%s", (int)archive->base_length,
                                            path, archive->suffixes[index]) :
                                   snprintf(part_path, sizeof part_path, "%s", path);
        if (length < 0 || (size_t)length >= sizeof part_path) { errno = ENAMETOOLONG; return false; }
        struct stat st;
        if (lstat(part_path, &st)) return false;
        if (!S_ISREG(st.st_mode) || st.st_size <= 0 || !nup_parts_append(&archive->parts, (uint64_t)st.st_size)) {
            errno = EINVAL;
            return false;
        }
        const uint64_t fields[] = {(uint64_t)st.st_size, (uint64_t)st.st_mtime, (uint64_t)st.st_ctime};
        for (size_t i = 0; i < sizeof fields / sizeof *fields; ++i)
            archive->stamp = (archive->stamp ^ fields[i]) * UINT64_C(1099511628211);
        if (split) {
            for (const unsigned char *p = (const unsigned char *)archive->suffixes[index]; *p; ++p)
                archive->stamp = (archive->stamp ^ *p) * UINT64_C(1099511628211);
        }
    }
    return true;
}

bool iz_archive_open(IzSwitchArchive *archive, const char *path) {
    return open_image(archive, path, false);
}

bool iz_sd_open_parts(IzSwitchArchive *archive, const char *path) {
    return open_image(archive, path, true);
}

void iz_archive_close(IzSwitchArchive *archive) {
    if (archive->file) fclose(archive->file);
    archive->file = NULL;
}

IzSwitchArchive *iz_archive_create(const char *path) {
    IzSwitchArchive *archive = malloc(sizeof *archive);
    if (archive && !iz_archive_open(archive, path)) {
        free(archive);
        return NULL;
    }
    return archive;
}

void iz_archive_destroy(IzSwitchArchive *archive) {
    if (!archive) return;
    iz_archive_close(archive);
    free(archive);
}

bool iz_archive_read(IzSwitchArchive *archive, uint64_t offset, void *data, size_t bytes) {
    return nup_parts_read(&archive->parts, offset, data, bytes);
}

uint64_t iz_archive_size(const IzSwitchArchive *archive) {
    return nup_parts_size(&archive->parts);
}

uint64_t iz_archive_layout_stamp(const IzSwitchArchive *archive) {
    if (!archive) return 0;
    uint64_t stamp = UINT64_C(14695981039346656037);
    for (unsigned part = 0; part < archive->parts.count; ++part) {
        stamp = (stamp ^ archive->parts.ends[part]) * UINT64_C(1099511628211);
        for (const unsigned char *p = (const unsigned char *)archive->suffixes[part]; *p; ++p)
            stamp = (stamp ^ *p) * UINT64_C(1099511628211);
    }
    return stamp;
}

unsigned iz_archive_part_count(const IzSwitchArchive *archive) {
    return archive ? archive->parts.count : 0;
}

uint64_t iz_archive_part_end(const IzSwitchArchive *archive, unsigned part) {
    return part < iz_archive_part_count(archive) ? archive->parts.ends[part] : 0;
}
