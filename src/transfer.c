#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include "transfer.h"
#include "sd_entry_count.h"
#include "nup_parts.h"
#include "settings.h"
#include "game_layout.h"
#include "switch_archive.h"
#include "mod_archive.h"
#include <zlib.h>

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

#ifndef IZ_TRANSFER_WHOLE_LIMIT
#define IZ_TRANSFER_WHOLE_LIMIT UINT32_MAX
#endif
#ifndef IZ_TRANSFER_AUTO_PART
#define IZ_TRANSFER_AUTO_PART ((uint64_t)IZ_SPLIT_MAX_MIB << 20)
#endif

enum {
    NAME_CAP = IZ_TRANSFER_NAME_CAP, PATH_CAP = 512, STAGING_CAP = 480, HEADER_CAP = 8192,
    CHUNK = 512 * 1024, SAMPLE = 64 * 1024, CHECKPOINT = 32 * 1024 * 1024, KEY_SIZE = 24,
    QUEUE_BODY_CAP = IZ_TRANSFER_QUEUE_CAP * (3 * NAME_CAP + 32)
};
static const char staging_prefix[] = ".brerun-resume-";
static const uint64_t state_magic = UINT64_C(0x4252554e00000001);

typedef struct {
    char name[NAME_CAP], key[KEY_SIZE + 1];
    uint64_t size, length, offset;
    char *code;
    bool expect;
} Upload;

typedef struct {
    uint64_t magic, size, part_size;
    char name[NAME_CAP], key[KEY_SIZE + 1];
} SavedUpload;

typedef struct {
    char staging[STAGING_CAP], target[PATH_CAP];
    SavedUpload saved;
    uint64_t offset;
    uint32_t tail;
    bool read_error; // Local verification failed. Never discard the checkpoint on this evidence.
} Output;

typedef struct {
    char staging[STAGING_CAP];
    unsigned id;
} SelectedJob;

#include "transfer_page.inc"

static bool stopped(const IzTransfer *transfer) {
    return atomic_load_explicit(&transfer->stop, memory_order_relaxed);
}

void iz_transfer_request(IzTransfer *transfer, unsigned job, IzTransferCommand command) {
    if (job && atomic_load(&transfer->job) == job) atomic_store(&transfer->command, (job << 2) | command);
}

static bool interrupted(const IzTransfer *transfer, unsigned job) {
    const unsigned command = atomic_load(&transfer->command);
    return stopped(transfer) || (job && command >> 2 == job && (command & 3) != IZ_TRANSFER_NEXT);
}

static int hex_digit(unsigned char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

static bool switch_upload(const char *name) {
    size_t base;
    const IzArchiveKind kind = iz_archive_kind(name, &base);
    return kind != IZ_ARCHIVE_NONE && !name[base];
}

static bool xci_upload(const char *name) {
    size_t base;
    return iz_archive_kind(name, &base) == IZ_ARCHIVE_XCI && !name[base];
}

static bool zip_upload(const char *name) {
    const size_t size = strlen(name);
    return size > 4 && !strcasecmp(name + size - 4, ".zip");
}

static bool upload_name_allowed(const char *name) {
    const size_t size = strlen(name);
    if (size <= 3 || name[0] == '.' || name[0] == ' ') return false;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (*p < 32 || *p == 127 || strchr("/\\:*?\"<>|", *p)) return false;
    return (size > 4 && !strcasecmp(name + size - 4, ".nup")) || switch_upload(name) || iz_mod_archive_suffix(name);
}

static size_t upload_header_size(const char *name) {
    return iz_mod_archive_suffix(name) == 3 ? 32 : zip_upload(name) ? 4 : xci_upload(name) ? IZ_XCI_HEADER_BYTES : switch_upload(name) ? 16 : 128;
}

static bool decode_name(const char *encoded, char name[NAME_CAP]) {
    size_t n = 0;
    while (*encoded) {
        unsigned char ch = *encoded++;
        if (ch == '%') {
            if (!encoded[0] || !encoded[1]) return false;
            const int hi = hex_digit(encoded[0]), lo = hex_digit(encoded[1]);
            if (hi < 0 || lo < 0) return false;
            ch = (unsigned char)(hi * 16 + lo);
            encoded += 2;
        }
        if (!ch || n + 1 >= NAME_CAP) return false;
        name[n++] = (char)ch;
    }
    name[n] = 0;
    return upload_name_allowed(name);
}

static bool number(const char *text, uint64_t *value) {
    if (!*text) return false;
    *value = 0;
    while (*text) {
        const unsigned digit = (unsigned)(*text++ - '0');
        if (digit > 9 || *value > (INT64_MAX - digit) / UINT64_C(10)) return false;
        *value = 10 * *value + digit;
    }
    return true;
}

static bool parse_fields(char *fields, Upload *upload, bool sending, bool queue) {
    bool length = false, size = false, offset = false;
    for (char *line = fields; *line;) {
        char *end = strstr(line, "\r\n");
        if (!end) return false;
        *end = 0;
        if (end == line) break;
        char *value = strchr(line, ':');
        if (!value || value == line || *line == ' ' || *line == '\t') return false;
        *value++ = 0;
        while (*value == ' ' || *value == '\t') ++value;
        char *tail = end;
        while (tail > value && (tail[-1] == ' ' || tail[-1] == '\t')) *--tail = 0;
        if (!strcasecmp(line, "Content-Length")) {
            if (length || !number(value, &upload->length)) return false;
            length = true;
        } else if (!strcasecmp(line, "Transfer-Encoding")) {
            return false;
        } else if (!strcasecmp(line, "X-BrewRun-Code")) {
            if (upload->code) return false;
            upload->code = value;
        } else if (!strcasecmp(line, "X-BrewRun-Name")) {
            if (upload->name[0] || !decode_name(value, upload->name)) return false;
        } else if (!strcasecmp(line, "X-BrewRun-Key")) {
            if (upload->key[0] || strlen(value) != KEY_SIZE) return false;
            for (unsigned i = 0; i < KEY_SIZE; ++i)
                if (hex_digit((unsigned char)value[i]) < 0) return false;
            strcpy(upload->key, value);
        } else if (!strcasecmp(line, "X-BrewRun-Size")) {
            if (size || !number(value, &upload->size)) return false;
            size = true;
        } else if (!strcasecmp(line, "X-BrewRun-Offset")) {
            if (offset || !number(value, &upload->offset)) return false;
            offset = true;
        } else if (!strcasecmp(line, "Expect")) {
            if (upload->expect || strcasecmp(value, "100-continue")) return false;
            upload->expect = true;
        }
        line = end + 2;
    }
    if (queue) return length && upload->length && upload->length <= QUEUE_BODY_CAP &&
        !size && !offset && !upload->name[0] && !upload->key[0] && !upload->expect;
    if (!upload->name[0] || !upload->key[0] || !size || upload->size < upload_header_size(upload->name)) return false;
    return sending ? length && offset && upload->offset <= upload->size &&
        upload->length == upload->size - upload->offset : !upload->length && !offset;
}

static bool parse_upload(char *fields, Upload *upload, bool sending) {
    return parse_fields(fields, upload, sending, false);
}

static bool allowed_for_receiver(const IzTransfer *transfer, const char *name, uint64_t size) {
    const size_t length = strlen(name);
    const size_t suffix = iz_mod_archive_suffix(name), stem = length - suffix;
    return upload_name_allowed(name) && !!suffix == transfer->mods && size >= upload_header_size(name) &&
        (transfer->usb || size <= IZ_TRANSFER_AUTO_PART * NUP_PART_LIMIT) && (!transfer->mods ||
        (length < 96 && stem && stem <= 91 && name[stem-1] != '.' && name[stem-1] != ' '));
}

static void queue_publish(IzTransfer *transfer) {
    const unsigned char *bytes = (const unsigned char *)&transfer->queue_draft;
    atomic_fetch_add(&transfer->queue_revision, 1);
    for (size_t i = 0; i < sizeof transfer->queue_draft; ++i) atomic_store(&transfer->queue_bytes[i], bytes[i]);
    atomic_fetch_add(&transfer->queue_revision, 1);
}

bool iz_transfer_queue(const IzTransfer *transfer, IzTransferQueue *out, unsigned *revision) {
    IzTransferQueue snapshot;
    unsigned char *bytes = (unsigned char *)&snapshot;
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        const unsigned before = atomic_load(&transfer->queue_revision);
        if (before & 1) continue;
        for (size_t i = 0; i < sizeof snapshot; ++i) bytes[i] = atomic_load(&transfer->queue_bytes[i]);
        if (atomic_load(&transfer->queue_revision) == before) {
            *out = snapshot;
            *revision = before;
            return true;
        }
    }
    return false;
}

static void queue_state(IzTransfer *transfer, const char *name, uint64_t size, IzTransferQueueState state, IzTransferStatus result) {
    IzTransferQueue *queue = &transfer->queue_draft;
    unsigned row = 0;
    while (row < queue->count && (strcmp(queue->items[row].name, name) || queue->items[row].size != size)) ++row;
    if (row == queue->count) {
        if (row == IZ_TRANSFER_QUEUE_CAP || !*name) return;
        ++queue->count;
        snprintf(queue->items[row].name, sizeof queue->items[row].name, "%s", name);
        queue->items[row].size = size;
    }
    queue->items[row].state = state;
    queue->items[row].result = result;
    queue_publish(transfer);
}

static void queue_result(IzTransfer *transfer, const Upload *upload, IzTransferStatus status) {
    const IzTransferQueueState state = status == IZ_TRANSFER_INSTALLED ? IZ_QUEUE_INSTALLED :
        status == IZ_TRANSFER_DONE || status == IZ_TRANSFER_SPLIT ? IZ_QUEUE_SAVED :
        status == IZ_TRANSFER_INTERRUPTED ? IZ_QUEUE_PAUSED : status == IZ_TRANSFER_CANCELLED ? IZ_QUEUE_CANCELLED : IZ_QUEUE_FAILED;
    queue_state(transfer, upload->name, upload->size, state, status);
}

void iz_transfer_install_message(const IzTransfer *transfer, char message[256]) {
    for (unsigned i = 0; i < 256; ++i) message[i] = atomic_load(&transfer->install_message[i]);
    message[255] = 0;
}

static uint64_t monotonic_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static ssize_t receive(const IzTransfer *transfer, int client, void *data, size_t size, uint64_t deadline,
                       unsigned job) {
    if (transfer->usb_read) {
        int n=transfer->usb_read(transfer->usb_source,data,size);
        return n>0 && (size_t)n<=size ? n : -1;
    }
    struct pollfd input = {.fd = client, .events = POLLIN};
    while (!interrupted(transfer, job) && monotonic_ms() < deadline) {
        const int ready = poll(&input, 1, 150);
        if (ready > 0) {
            if (!(input.revents & (POLLIN | POLLHUP))) return -1;
            const ssize_t got = recv(client, data, size, 0);
            if (got < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
            return got;
        }
        if (ready < 0 && errno != EINTR) break;
    }
    return -1;
}

static bool send_all(int client, const char *data, size_t size) {
    while (size) {
#ifdef MSG_NOSIGNAL
        const ssize_t sent = send(client, data, size, MSG_NOSIGNAL);
#else
        const ssize_t sent = send(client, data, size, 0);
#endif
        if (sent < 0 && errno == EINTR) continue;
        if (sent <= 0) return false;
        data += sent;
        size -= (size_t)sent;
    }
    return true;
}

static void respond_bytes(int client, const char *status, const char *type, const char *body, size_t size) {
    char header[240];
    const int bytes = snprintf(header, sizeof(header), "HTTP/1.1 %s\r\nContent-Type: %s\r\n"
        "Content-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\n\r\n", status, type, size);
    if (bytes > 0 && (size_t)bytes < sizeof(header) && send_all(client, header, bytes))
        send_all(client, body, size);
}

static void respond(int client, const char *status, const char *type, const char *body) {
    respond_bytes(client, status, type, body, strlen(body));
}

static IzTransferStatus path_status(const char *path) {
    struct stat st;
#ifdef __SWITCH__
    const int result = stat(path, &st);
#else
    const int result = lstat(path, &st);
#endif
    if (!result) return IZ_TRANSFER_EXISTS;
    return errno == ENOENT ? IZ_TRANSFER_READY : IZ_TRANSFER_DISK_ERROR;
}

static bool path_available(const char *path) {
    return path_status(path) == IZ_TRANSFER_READY;
}

static IzTransferStatus destination_status(const IzTransfer *transfer, const Output *out) {
    IzTransferStatus status = path_status(out->target);
    if (status != IZ_TRANSFER_READY) return status;
    DIR *dir = opendir(transfer->directory);
    if (!dir) return IZ_TRANSFER_DISK_ERROR;
    const char *name = strrchr(out->target, '/') + 1;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) status = IZ_TRANSFER_DISK_ERROR;
            break;
        }
        if (!strcasecmp(entry->d_name, name)) {
            status = IZ_TRANSFER_EXISTS;
            break;
        }
    }
    return closedir(dir) ? IZ_TRANSFER_DISK_ERROR : status;
}

static uint32_t fingerprint(const void *data, size_t size) {
    const unsigned char *bytes = data;
    uint32_t value = 2166136261u;
    for (size_t i = 0; i < size; ++i) value = (value ^ bytes[i]) * 16777619u;
    return value;
}

static void set_filename(IzTransfer *transfer, const char *name) {
    for (size_t i = 0; i < NAME_CAP; ++i) {
        atomic_store_explicit(&transfer->filename[i], (unsigned char)name[i], memory_order_relaxed);
        if (!name[i]) break;
    }
}

void iz_transfer_filename(const IzTransfer *transfer, char name[IZ_TRANSFER_NAME_CAP]) {
    for (size_t i = 0; i < NAME_CAP - 1; ++i) {
        name[i] = (char)atomic_load_explicit(&transfer->filename[i], memory_order_relaxed);
        if (!name[i]) return;
    }
    name[NAME_CAP - 1] = 0;
}

static bool staged_path(const Output *out, unsigned part, char path[PATH_CAP]) {
    path[0]=0;
    if (part>=NUP_PART_LIMIT || (!out->saved.part_size && part)) { errno=EINVAL; return false; }
    int length;
    if (out->saved.part_size && switch_upload(out->saved.name))
        length=snprintf(path, PATH_CAP, "%s/data/%s.%03u", out->staging, out->saved.name, part + 1);
    else if (out->saved.part_size)
        length=snprintf(path, PATH_CAP, "%s/data/%03u", out->staging, part + 1);
    else
        length=snprintf(path, PATH_CAP, "%s/data/original", out->staging);
    if (length>0 && length<PATH_CAP) return true;
    path[0]=0;
    errno=ENAMETOOLONG;
    return false;
}

static bool stage_path(Output *out, const char *directory, const char *filename, uint64_t size, const char *key) {
    const uint32_t name = fingerprint(filename, strlen(filename));
    const int n = snprintf(out->staging, sizeof(out->staging), "%s/%s%08" PRIx32 "-%" PRIu64 "-%s",
        directory, staging_prefix, name, size, key);
    if (n > 0 && (size_t)n < sizeof(out->staging)) return true;
    out->staging[0] = 0;
    return false;
}

static bool target_path(Output *out, const char *directory) {
    const int n = snprintf(out->target, sizeof(out->target), "%s/%s", directory, out->saved.name);
    if (n <= 0 || (size_t)n >= sizeof(out->target)) return false;
    if (out->saved.part_size && switch_upload(out->saved.name) &&
        strlen(out->staging) + sizeof "/data/.001" + strlen(out->saved.name) > PATH_CAP) return false;
    if (out->saved.part_size && !switch_upload(out->saved.name)) {
        char *stem = out->target + n - 4;
        while (stem[-1] == ' ' || stem[-1] == '.') --stem;
        *stem = 0;
    }
    return true;
}

static bool publish(const IzTransfer *transfer, unsigned selection, const Output *out) {
    // Scanning a large library and checking the target can block on SD I/O.
    // Honor a stop, pause or cancel before committing the rename.
    if (!path_available(out->target) || interrupted(transfer, selection)) return false;
    char source[PATH_CAP];
    if (out->saved.part_size)
        snprintf(source, sizeof(source), "%s/data", out->staging);
    else if (!staged_path(out, 0, source)) return false;
#ifdef __SWITCH__
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd || strncmp(source, "sdmc:/", 6) || strncmp(out->target, "sdmc:/", 6)) return false;
    return R_SUCCEEDED(out->saved.part_size ? fsFsRenameDirectory(sd, source + 5, out->target + 5) :
                                             fsFsRenameFile(sd, source + 5, out->target + 5));
#else
    return rename(source, out->target) == 0;
#endif
}

static bool remove_job(const Output *out) {
    char folder[PATH_CAP];
    snprintf(folder, sizeof(folder), "%s/data", out->staging);
    DIR *dir = opendir(folder);
    if (dir) {
        bool ok = true, original = false, parts[NUP_PART_LIMIT + 1] = {0};
        char family[NAME_CAP] = "";
        bool bare = false;
        for (;;) {
            errno = 0;
            const struct dirent *entry = readdir(dir);
            if (!entry) {
                if (errno) ok = false;
                break;
            }
            const char *name = entry->d_name;
            if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
            if (!strcmp(name, "original")) {
                original = true;
                continue;
            }
            const char *digits = name;
            size_t base;
            if (iz_archive_kind(name, &base) && name[base] == '.' && base < sizeof family) {
                char candidate[NAME_CAP];
                memcpy(candidate, name, base);
                candidate[base] = 0;
                if (!switch_upload(candidate) || bare || (family[0] && strcmp(family, candidate))) {
                    ok = false;
                    continue;
                }
                strcpy(family, candidate);
                digits = name + base + 1;
            } else {
                bare = true;
                if (family[0]) ok = false;
            }
            const unsigned part = (unsigned)strtoul(digits, NULL, 10);
            if (strlen(digits) != 3 || strspn(digits, "0123456789") != 3 || !part || part > NUP_PART_LIMIT) {
                ok = false;
                continue;
            }
            parts[part] = true;
        }
        if (closedir(dir) || !ok || (original && (bare || family[0]))) return false;
        if (original) {
            char path[PATH_CAP];
            snprintf(path, sizeof(path), "%s/data/original", out->staging);
            if (unlink(path)) return false;
        }
        for (unsigned part = 1; part <= NUP_PART_LIMIT; ++part) {
            if (!parts[part]) continue;
            char path[PATH_CAP];
            const int length = snprintf(path, sizeof(path), "%s/data/%s%s%03u", out->staging,
                                        family, family[0] ? "." : "", part);
            if (length < 0 || (size_t)length >= sizeof path) return false;
            if (unlink(path)) return false;
        }
        if (rmdir(folder)) return false;
    } else if (errno != ENOENT) {
        return false;
    }
    char state[PATH_CAP];
    snprintf(state, sizeof(state), "%s/state", out->staging);
    if (unlink(state) && errno != ENOENT) return false;
    return !rmdir(out->staging) || errno == ENOENT;
}

static int reserve(const Output *out, unsigned part, uint64_t at) {
    char path[PATH_CAP];
    if (!staged_path(out, part, path)) return -1;
    uint64_t size = out->saved.size;
    if (!size || (out->saved.part_size && part>(size-1)/out->saved.part_size)) {
        errno=EINVAL;
        return -1;
    }
    if (out->saved.part_size) {
        size -= part * out->saved.part_size;
        if (size > out->saved.part_size) size = out->saved.part_size;
    }
    // A nonzero offset depends on bytes already on disk. Never create
    // a replacement with a zero-filled prefix if that part disappeared.
    if (at >= size) { errno = EINVAL; return -1; }
    int fd = at ? -1 : open(path, O_RDWR | O_CREAT | O_EXCL, 0666);
    const bool created = fd >= 0;
    if (!created) {
        if (!at && errno != EEXIST) return -1;
        fd = open(path, O_RDWR);
        if (fd < 0) return -1;
        struct stat status;
        if (fstat(fd, &status) || !S_ISREG(status.st_mode) ||
            ((uint64_t)status.st_size != size && (at || status.st_size))) {
            close(fd);
            errno = EIO;
            return -1;
        }
        if (status.st_size) return fd;
        // A stop between creation and allocation can leave the next part empty.
        // The incoming stream starts at byte zero for this part.
    }
    if (ftruncate(fd, (off_t)size)) {
        const int error = errno;
        close(fd);
        if (created) unlink(path);
        errno = error;
        return -1;
    }
    return fd;
}

static bool output_read(void *user, uint64_t offset, void *data, size_t size) {
    Output *out = user;
    if (!iz_span(offset, size, out->saved.size)) return false;
    unsigned char *dst = data;
    const uint64_t part = out->saved.part_size;
    while (size) {
        const unsigned index = part ? (unsigned)(offset / part) : 0;
        const uint64_t at = part ? offset % part : offset;
        const size_t amount = part && part - at < size ? (size_t)(part - at) : size;
        char path[PATH_CAP];
        if (!staged_path(out, index, path)) { out->read_error=true; return false; }
        const int fd = open(path, O_RDONLY);
        if (fd < 0) { out->read_error = true; return false; }
        size_t read_size = 0;
        if (lseek(fd, (off_t)at, SEEK_SET) >= 0) {
            while (read_size < amount) {
                const ssize_t got = read(fd, dst + read_size, amount - read_size);
                if (got < 0 && errno == EINTR) continue;
                if (got <= 0) break;
                read_size += (size_t)got;
            }
        }
        if (close(fd) || read_size != amount) {
            out->read_error = true;
            return false;
        }
        size -= amount;
        dst += amount;
        offset += amount;
    }
    return true;
}

static bool check_xci(Output *out) {
    return iz_archive_check_xci(output_read, out, out->saved.size);
}

// Transport checks the ZIP envelope; the existing mod importer checks entries/CRC before installation.
static bool check_zip(Output *out) {
    const size_t size = out->saved.size < 65557 ? (size_t)out->saved.size : 65557;
    if (size < 22) return false;
    unsigned char *tail = malloc(size);
    if (!tail) { out->read_error = true; return false; }
    bool valid = false;
    if (output_read(out, out->saved.size - size, tail, size)) {
        for (size_t i = size - 22 + 1; i-- > 0;) {
            if (memcmp(tail + i, "PK\5\6", 4)) continue;
            const unsigned char *e = tail + i;
            const unsigned comment = e[20] | (unsigned)e[21] << 8;
            if (i + 22 + comment != size) continue;
            uint64_t entries = e[10] | (unsigned)e[11] << 8;
            uint64_t central_size = iz_le32(e + 12), central_at = iz_le32(e + 16);
            uint64_t end = out->saved.size - size + i;
            if (e[4] || e[5] || e[6] || e[7] || e[8] != e[10] || e[9] != e[11]) break;
            // PKWARE APPNOTE 4.3.14/4.3.15: one-disk ZIP64 footer and locator.
            unsigned char locator[20];
            const bool zip64 = end >= sizeof locator &&
                output_read(out, end - sizeof locator, locator, sizeof locator) && !memcmp(locator, "PK\6\7", 4);
            if (zip64) {
                unsigned char record[56];
                const uint64_t record_at = iz_le64(locator + 8);
                if (iz_le32(locator + 4) || iz_le32(locator + 16) != 1 ||
                    !iz_span(record_at, sizeof record, end - sizeof locator) ||
                    !output_read(out, record_at, record, sizeof record) || memcmp(record, "PK\6\6", 4) ||
                    iz_le64(record + 4) < 44 || iz_le64(record + 4) != end - sizeof locator - record_at - 12 ||
                    iz_le32(record + 16) || iz_le32(record + 20) || iz_le64(record + 24) != iz_le64(record + 32)) break;
                if ((entries != UINT16_MAX && entries != iz_le64(record + 32)) ||
                    (central_size != UINT32_MAX && central_size != iz_le64(record + 40)) ||
                    (central_at != UINT32_MAX && central_at != iz_le64(record + 48))) break;
                entries = iz_le64(record + 32);
                central_size = iz_le64(record + 40);
                central_at = iz_le64(record + 48);
                end = record_at;
            } else if (entries == UINT16_MAX || central_size == UINT32_MAX || central_at == UINT32_MAX) break;
            valid = entries && entries <= 4096 && central_size &&
                iz_span(central_at, central_size, end) && central_size == end - central_at;
            break;
        }
    }
    free(tail);
    return valid;
}

// 7z signature/start header and next-header bounds/CRCs. Entry CRCs, links,
// resource paths and the selected TitleID are checked by the importer.
static bool check_7z(Output *out, const IzTransfer *transfer, unsigned job) {
    unsigned char header[32], bytes[64 * 1024];
    if (out->saved.size < sizeof header || !output_read(out, 0, header, sizeof header) ||
        memcmp(header, "7z\xbc\xaf\x27\x1c", 6) || header[6] ||
        crc32(0, header + 12, 20) != iz_le32(header + 8)) return false;
    const uint64_t offset = iz_le64(header + 12), size = iz_le64(header + 20);
    if (!size || !iz_span(offset, size, out->saved.size - sizeof header) ||
        offset + size != out->saved.size - sizeof header) return false;
    uLong crc = crc32(0, Z_NULL, 0);
    for (uint64_t at = 0; at < size;) {
        if (interrupted(transfer, job)) return false;
        const size_t count = size-at < sizeof bytes ? (size_t)(size-at) : sizeof bytes;
        if (!output_read(out, sizeof header + offset + at, bytes, count)) return false;
        crc = crc32(crc, bytes, count); at += count;
    }
    return crc == iz_le32(header + 28);
}

static bool read_state(FILE *file, Output *out) {
    const size_t bytes = fread(&out->saved, 1, sizeof(out->saved), file);
    if (bytes != sizeof(out->saved) || out->saved.magic != state_magic ||
        out->saved.size > INT64_MAX || out->saved.part_size > UINT32_MAX ||
        (out->saved.part_size && (out->saved.size - 1) / out->saved.part_size >= NUP_PART_LIMIT) ||
        !memchr(out->saved.name, 0, sizeof(out->saved.name)) || !upload_name_allowed(out->saved.name) ||
        out->saved.size < upload_header_size(out->saved.name) ||
        out->saved.key[KEY_SIZE] || strlen(out->saved.key) != KEY_SIZE) return false;
    for (unsigned i = 0; i < KEY_SIZE; ++i)
        if (hex_digit((unsigned char)out->saved.key[i]) < 0) return false;

    char line[64];
    while (fgets(line, sizeof(line), file)) {
        uint64_t offset;
        uint32_t tail;
        const char *digits = strchr(line, ' ');
        if (digits && strlen(digits + 1) == 9 && digits[9] == '\n' &&
            strspn(digits + 1, "0123456789abcdef") == 8 &&
            sscanf(line, "%" SCNu64 " %8" SCNx32, &offset, &tail) == 2 &&
            offset >= upload_header_size(out->saved.name) && offset > out->offset && offset <= out->saved.size) {
            out->offset = offset;
            out->tail = tail;
        }
    }
    return !ferror(file);
}

static bool tail_hash(Output *out, uint64_t position, uint32_t *hash) {
    const size_t size = position < SAMPLE ? (size_t)position : SAMPLE;
    unsigned char *buffer = malloc(size);
    if (!buffer) { out->read_error = true; return false; }
    const bool ok = output_read(out, position - size, buffer, size);
    if (ok) *hash = fingerprint(buffer, size);
    free(buffer);
    return ok;
}

static bool check_parts(Output *out, uint64_t through, bool publishing) {
    if (!through) return true;
    const uint64_t step = out->saved.part_size ? out->saved.part_size : out->saved.size;
    const unsigned parts = (unsigned)((through - 1) / step + 1);
    if (publishing && out->saved.part_size) {
        // The entire directory will be renamed, including unexpected files.
        char folder[PATH_CAP];
        snprintf(folder, sizeof folder, "%s/data", out->staging);
        uint64_t count;
        if (!br_sd_entry_count(folder, &count)) { out->read_error = true; return false; }
        if (count != parts) return false;
    }
    for (unsigned i = 0; i < parts; ++i) {
        char path[PATH_CAP];
        struct stat status;
        if (!staged_path(out, i, path)) { out->read_error=true; return false; }
        const uint64_t remaining = out->saved.size - i * step;
        const uint64_t expected = remaining < step ? remaining : step;
        if (stat(path, &status)) {
            if (errno != ENOENT) out->read_error = true;
            return false;
        }
        if (!S_ISREG(status.st_mode) || (uint64_t)status.st_size != expected) return false;
    }
    return true;
}

static bool verify_checkpoint(Output *out) {
    if (!out->offset) return true;
    if (!check_parts(out, out->offset, false)) return false;
    uint32_t hash;
    return tail_hash(out, out->offset, &hash) && hash == out->tail;
}

typedef enum { JOB_NEW, JOB_SAVED, JOB_UNREADABLE, JOB_IO_ERROR } JobState;

static JobState load_job(Output *out, const Upload *upload, const char *directory) {
    if (!stage_path(out, directory, upload->name, upload->size, upload->key)) return JOB_UNREADABLE;
    char state[PATH_CAP];
    snprintf(state, sizeof(state), "%s/state", out->staging);
    FILE *file = fopen(state, "rb");
    if (!file) return errno == ENOENT ? JOB_NEW : JOB_IO_ERROR;
    const bool valid = read_state(file, out);
    const bool read_failed = ferror(file);
    if (fclose(file) || read_failed) return JOB_IO_ERROR;
    if (!valid || out->saved.size != upload->size || strcmp(out->saved.name, upload->name) ||
        strcmp(out->saved.key, upload->key) || !target_path(out, directory) || !verify_checkpoint(out))
        return out->read_error ? JOB_IO_ERROR : JOB_UNREADABLE;
    return JOB_SAVED;
}

static void select_job(IzTransfer *transfer, SelectedJob *selection, const char *staging) {
    if (!strcmp(selection->staging, staging)) return;
    if (*staging) selection->id = selection->id == UINT_MAX >> 2 ? 1 : selection->id + 1;
    strcpy(selection->staging, staging);
    atomic_store(&transfer->job, *staging ? selection->id : 0);
}

static IzTransferCommand take_command(IzTransfer *transfer, const SelectedJob *selection) {
    const unsigned command = atomic_exchange(&transfer->command, 0);
    return selection->staging[0] && command >> 2 == selection->id ? command & 3 : 0;
}

static void update_pending(IzTransfer *transfer, SelectedJob *selection) {
    if (transfer->usb) return;
    DIR *dir = opendir(transfer->directory);
    unsigned count = 0;
    Output first = {0}, next = {0};
    bool after_selected = false;
    bool complete = false;
    while (dir) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) { complete = !errno; break; }
        if (strncmp(entry->d_name, staging_prefix, sizeof(staging_prefix) - 1)) continue;
        char state[PATH_CAP];
        const int n = snprintf(state, sizeof(state), "%s/%s/state", transfer->directory, entry->d_name);
        if (n <= 0 || (size_t)n >= sizeof(state)) continue;
        FILE *file = fopen(state, "rb");
        if (!file) {
            if (errno == ENOENT || errno == ENOTDIR) continue;
            break;
        }
        Output out = {0};
        const bool valid = read_state(file, &out);
        const bool failed = ferror(file);
        if (fclose(file) || failed) break;
        if (!valid || !stage_path(&out, transfer->directory, out.saved.name, out.saved.size, out.saved.key) ||
            strcmp(strrchr(out.staging, '/') + 1, entry->d_name)) continue;
        if (selection) {
            if (!count) first = out;
            if (after_selected && !next.staging[0]) next = out;
            if (!strcmp(out.staging, selection->staging)) after_selected = true;
        }
        ++count;
    }
    // A partial listing must not replace the last known count or selected job.
    if (!dir || closedir(dir) || !complete) {
        if (selection && !selection->staging[0] && atomic_load(&transfer->status)==IZ_TRANSFER_READY)
            atomic_store(&transfer->status, IZ_TRANSFER_READ_ERROR);
        return;
    }
    if (selection && count) {
        const Output *chosen = next.staging[0] ? &next : &first;
        set_filename(transfer, chosen->saved.name);
        atomic_store(&transfer->received, chosen->offset);
        atomic_store(&transfer->total, chosen->saved.size);
        atomic_store(&transfer->status, IZ_TRANSFER_INTERRUPTED);
        queue_state(transfer, chosen->saved.name, chosen->saved.size, IZ_QUEUE_PAUSED, IZ_TRANSFER_INTERRUPTED);
        select_job(transfer, selection, chosen->staging);
    }
    atomic_store(&transfer->pending, count);
}

static IzTransferStatus cancel_job(IzTransfer *transfer, SelectedJob *selection, const Output *out) {
    if (!out->staging[0] || !remove_job(out)) return IZ_TRANSFER_DISK_ERROR;
    const bool current = !strcmp(selection->staging, out->staging);
    if (current) {
        char name[NAME_CAP];
        iz_transfer_filename(transfer, name);
        queue_state(transfer, name, atomic_load(&transfer->total), IZ_QUEUE_CANCELLED, IZ_TRANSFER_CANCELLED);
        select_job(transfer, selection, "");
        atomic_store(&transfer->received, 0);
        atomic_store(&transfer->total, 0);
        atomic_store(&transfer->status, IZ_TRANSFER_CANCELLED);
    }
    update_pending(transfer, current ? selection : NULL);
    return IZ_TRANSFER_CANCELLED;
}

static IzTransferStatus new_destination(const IzTransfer *transfer, const Upload *upload, Output *out) {
    out->saved = (SavedUpload){.magic = state_magic, .size = upload->size};
    strcpy(out->saved.name, upload->name);
    strcpy(out->saved.key, upload->key);
    if (!transfer->mods && transfer->part_size && upload->size > transfer->part_size)
        out->saved.part_size = transfer->part_size;
    // A configured small split must never create an unreadable part 101.
    if (out->saved.part_size && (upload->size-1)/out->saved.part_size>=NUP_PART_LIMIT) {
        if (!transfer->usb || (upload->size-1)/IZ_TRANSFER_AUTO_PART>=NUP_PART_LIMIT)
            return IZ_TRANSFER_FILE_LIMIT;
        out->saved.part_size=IZ_TRANSFER_AUTO_PART;
    }
    if (!target_path(out, transfer->directory)) return IZ_TRANSFER_DISK_ERROR;
    return destination_status(transfer, out);
}

static IzTransferStatus prepare_job(IzTransfer *transfer, const Upload *upload, Output *out) {
    const IzTransferStatus destination = new_destination(transfer, upload, out);
    if (destination != IZ_TRANSFER_READY) return destination;
    struct statvfs space;
    if (!statvfs(transfer->directory, &space) && space.f_frsize &&
        (upload->size - 1) / space.f_frsize >= space.f_bavail) return IZ_TRANSFER_NO_SPACE;

    if (!remove_job(out) || mkdir(out->staging, 0777)) return IZ_TRANSFER_DISK_ERROR;
    char path[PATH_CAP];
    snprintf(path, sizeof(path), "%s/data", out->staging);
    IzTransferStatus failure = IZ_TRANSFER_DISK_ERROR;
    if (mkdir(path, 0777)) goto failed;
    int fd = reserve(out, 0, 0);
    if (fd < 0 && !transfer->mods && !out->saved.part_size && upload->size > IZ_TRANSFER_WHOLE_LIMIT) {
        if ((upload->size-1)/IZ_TRANSFER_AUTO_PART>=NUP_PART_LIMIT) {
            failure = IZ_TRANSFER_FILE_LIMIT;
            goto failed;
        }
        out->saved.part_size = IZ_TRANSFER_AUTO_PART;
        if (!target_path(out, transfer->directory)) goto failed;
        const IzTransferStatus split = destination_status(transfer, out);
        if (split != IZ_TRANSFER_READY) {
            failure = split;
            goto failed;
        }
        fd = reserve(out, 0, 0);
    }
    if (fd < 0) {
        if (errno == ENOSPC) failure = IZ_TRANSFER_NO_SPACE;
        else if (transfer->mods && (errno == EFBIG || errno == EINVAL) && upload->size > IZ_TRANSFER_WHOLE_LIMIT)
            failure = IZ_TRANSFER_FILE_LIMIT;
        goto failed;
    }
    if (close(fd)) goto failed;
    snprintf(path, sizeof(path), "%s/state", out->staging);
    FILE *file = fopen(path, "wb");
    if (!file) goto failed;
    const bool saved = fwrite(&out->saved, sizeof(out->saved), 1, file) == 1 &&
                       !fflush(file) && !fsync(fileno(file));
    if (fclose(file) || !saved) goto failed;
    update_pending(transfer, NULL);
    return IZ_TRANSFER_READY;

failed:
    remove_job(out);
    return failure;
}

static bool flush_part(int *fd) {
    if (*fd < 0) return true;
    const int saved = fsync(*fd), error = errno;
    const int closed = close(*fd);
    *fd = -1;
    if (saved) errno = error;
    return !saved && !closed;
}

static bool checkpoint(Output *out, int *fd, uint64_t position) {
    if (position <= out->offset) return true;
    uint32_t hash;
    if (!flush_part(fd) || !tail_hash(out, position, &hash)) return false;
    char state[PATH_CAP];
    snprintf(state, sizeof(state), "%s/state", out->staging);
    FILE *file = fopen(state, "ab");
    if (!file) return false;
    /* A leading newline keeps the next record separate after a torn write. */
    const bool saved = fprintf(file, "\n%" PRIu64 " %08" PRIx32 "\n", position, hash) > 0 &&
                       !fflush(file) && !fsync(fileno(file));
    if (fclose(file) || !saved) return false;
    out->offset = position;
    out->tail = hash;
    return true;
}

static IzTransferStatus write_upload(IzTransfer *transfer, int client, const Upload *upload,
                                     Output *out, JobState job, unsigned selection,
                                     const unsigned char *initial, size_t initial_size) {
    if (initial_size > upload->length || initial_size > CHUNK) return IZ_TRANSFER_INVALID;
    unsigned char *buffer = malloc(CHUNK);
    if (!buffer) return IZ_TRANSFER_DISK_ERROR;
    memcpy(buffer, initial, initial_size);
    size_t buffered = initial_size;
    uint64_t position = out->offset;
    uint64_t rate_at = monotonic_ms(), rate_position = position;
    atomic_store(&transfer->bytes_per_second, 0);
    atomic_store(&transfer->seconds_left, UINT64_MAX);
    atomic_store(&transfer->rate_updated_ms, rate_at);
    IzTransferStatus result = IZ_TRANSFER_INTERRUPTED;
    int file = -1;
    unsigned file_index = NUP_PART_LIMIT;
    const bool archive = switch_upload(upload->name), xci = xci_upload(upload->name), zip = zip_upload(upload->name);
    const bool seven = iz_mod_archive_suffix(upload->name) == 3;
    if (!position) {
        size_t header_size = upload_header_size(upload->name);
        size_t image_start = 0;
        for (;;) {
            while (buffered < header_size && !interrupted(transfer, selection)) {
                const ssize_t got = receive(transfer, client, buffer + buffered, header_size - buffered,
                                            monotonic_ms() + 20000, selection);
                if (got <= 0) goto done;
                buffered += (size_t)got;
            }
            if (interrupted(transfer, selection)) goto done;
            if (!xci || !memcmp(buffer + image_start + IZ_XCI_HEAD_OFFSET, "HEAD", 4)) break;
            // Only request the extra prefix if the ordinary card header is absent.
            if (image_start || upload->size < IZ_XCI_PREFIX_BYTES + IZ_XCI_HEADER_BYTES) {
                result = IZ_TRANSFER_INVALID;
                goto done;
            }
            image_start = IZ_XCI_PREFIX_BYTES;
            header_size = image_start + IZ_XCI_HEADER_BYTES;
        }
        if (!xci && (seven ? memcmp(buffer, "7z\xbc\xaf\x27\x1c", 6) : zip ? memcmp(buffer, "PK\3\4", 4) :
            archive ? memcmp(buffer, "PFS0", 4) :
            memcmp(buffer, "NUP\1", 4) || iz_le64(buffer + 64) != upload->size)) {
            result = IZ_TRANSFER_INVALID;
            goto done;
        }
        if (job == JOB_NEW) {
            result = prepare_job(transfer, upload, out);
            if (result != IZ_TRANSFER_READY) goto done;
        }
    }

    result = IZ_TRANSFER_INTERRUPTED;
    const uint64_t step = out->saved.part_size ? out->saved.part_size : upload->size;
    while (position < upload->size) {
        const unsigned limit = atomic_load(&transfer->limit_mib);
        const uint64_t started = limit ? monotonic_ms() : 0;
        const uint64_t left = upload->size - position;
        const size_t want = left < CHUNK ? (size_t)left : CHUNK;
        while (buffered < want && !interrupted(transfer, selection)) {
            const ssize_t got = receive(transfer, client, buffer + buffered, want - buffered,
                                        monotonic_ms() + 20000, selection);
            if (got <= 0) break;
            buffered += (size_t)got;
        }
        size_t written = 0;
        while (written < buffered) {
            const unsigned index = (unsigned)(position / step);
            const uint64_t at = position % step;
            if (file < 0 || file_index != index) {
                if (!flush_part(&file)) goto disk_error;
                file = reserve(out, index, at);
                if (file < 0 || lseek(file, (off_t)at, SEEK_SET) < 0) goto disk_error;
                file_index = index;
            }
            size_t amount = buffered - written;
            if (step - at < amount) amount = (size_t)(step - at);
            const uint64_t until_checkpoint = CHECKPOINT - position % CHECKPOINT;
            if (until_checkpoint < amount) amount = (size_t)until_checkpoint;
            const ssize_t stored = write(file, buffer + written, amount);
            if (stored < 0 && errno == EINTR) continue;
            if (stored <= 0) goto disk_error;
            written += (size_t)stored;
            position += (size_t)stored;
            if (!transfer->usb && position % CHECKPOINT == 0 && !checkpoint(out, &file, position)) goto disk_error;
        }
        // Charge actual I/O time to this chunk. Never accumulate debt after a slow write.
        if (limit && written) {
            const uint64_t until=started+(uint64_t)written*1000/((uint64_t)limit<<20);
            while (!interrupted(transfer,selection) && atomic_load(&transfer->limit_mib)==limit) {
                uint64_t now=monotonic_ms();
                if (now>=until) break;
                const long ms=until-now>20 ? 20 : (long)(until-now);
                struct timespec delay={.tv_nsec=ms*1000000L};
                nanosleep(&delay,NULL);
            }
        }
        atomic_store_explicit(&transfer->received, position, memory_order_relaxed);
        const uint64_t now = monotonic_ms();
        if (now - rate_at >= 500) {
            const uint64_t speed = (position - rate_position) * 1000 / (now - rate_at);
            atomic_store(&transfer->bytes_per_second, speed);
            atomic_store(&transfer->seconds_left, speed ? (upload->size - position + speed - 1) / speed : UINT64_MAX);
            atomic_store(&transfer->rate_updated_ms, now);
            rate_position = position;
            rate_at = now;
        }
        if (buffered < want || interrupted(transfer, selection)) break;
        buffered = 0;
    }

    // Only Wi-Fi can resume. USB flushes each part at close, without
    // reopening and hashing the file every 32 MiB during a long transfer.
    if (!transfer->usb && !checkpoint(out, &file, position)) goto disk_error;
    if (!flush_part(&file)) goto disk_error;
    if (transfer->usb) out->offset=position;
    if (position < upload->size || interrupted(transfer, selection)) goto done;
    NupPreview preview;
    errno = 0;
    const bool valid = seven ? check_7z(out, transfer, selection) : zip ? check_zip(out) : xci ? check_xci(out) :
        archive ? iz_archive_check_pfs0(output_read, out, upload->size) :
        nup_preview((NupSource){.user = out, .read = output_read, .size = upload->size}, &preview) && !preview.incomplete;
    if (interrupted(transfer, selection)) goto done;
    // Read failures and archive table allocation failures are inconclusive.
    // The full checkpoint can be verified again by a zero-byte resume request.
    if (out->read_error || (!valid && errno == ENOMEM)) {
        result = IZ_TRANSFER_READ_ERROR;
    } else if (!valid) {
        result = IZ_TRANSFER_INVALID;
        if (!remove_job(out)) result = IZ_TRANSFER_DISK_ERROR;
    } else if (interrupted(transfer, selection)) {
        goto done;
    } else {
        result = destination_status(transfer, out);
        if (result != IZ_TRANSFER_READY) goto done;
        if (!check_parts(out, upload->size, true)) {
            result = out->read_error ? IZ_TRANSFER_READ_ERROR : IZ_TRANSFER_RESUME_ERROR;
            goto done;
        }
        if (!publish(transfer, selection, out)) {
            if (interrupted(transfer, selection)) {
                result = IZ_TRANSFER_INTERRUPTED;
                goto done;
            }
            result = destination_status(transfer, out);
            if (result == IZ_TRANSFER_READY) result = IZ_TRANSFER_DISK_ERROR;
            goto done;
        }
        result = out->saved.part_size ? IZ_TRANSFER_SPLIT : IZ_TRANSFER_DONE;
        remove_job(out);
        const IzTransferTotals previous = iz_transfer_totals(transfer);
        const unsigned next = previous.files + 1;
        atomic_store(&transfer->completed_bytes[next & 1], previous.bytes + upload->size);
        atomic_store(&transfer->completed, next);
    }
    goto done;

disk_error:
    result = out->read_error ? IZ_TRANSFER_READ_ERROR : errno == ENOSPC ? IZ_TRANSFER_NO_SPACE : IZ_TRANSFER_DISK_ERROR;
done:
    if (file >= 0) close(file);
    atomic_store(&transfer->received, out->offset);
    update_pending(transfer, NULL);
    free(buffer);
    return result;
}

static void upload_reply(int client, IzTransferStatus status, bool mods) {
    const char *code = "500 Internal Server Error", *message = "Could not write the SD card.";
    switch (status) {
        case IZ_TRANSFER_DONE: code = "201 Created"; message = mods ? "Archive saved. Open Mods to finish automatic installation." : "File saved to SD:/Games/."; break;
        case IZ_TRANSFER_INSTALLED: code = "201 Created"; message = "Mod installed. Choose it in Mods to enable it."; break;
        case IZ_TRANSFER_SPLIT: code = "201 Created"; message = "File saved in parts to SD:/Games/."; break;
        case IZ_TRANSFER_EXISTS: code = "409 Conflict"; message = "A file or folder with this name already exists."; break;
        case IZ_TRANSFER_INVALID: code = "422 Unprocessable Content"; message = mods ? "Invalid or incomplete mod archive." : "Invalid or incomplete game archive."; break;
        case IZ_TRANSFER_INTERRUPTED: code = "409 Conflict"; message = "Transfer paused. Select the same file to resume."; break;
        case IZ_TRANSFER_READ_ERROR: message = "Could not verify the saved data. Select the same file to retry."; break;
        case IZ_TRANSFER_CANCELLED: code = "409 Conflict"; message = "Transfer cancelled. Partial data removed."; break;
        case IZ_TRANSFER_RESUME_ERROR: code = "409 Conflict"; message = "Saved transfer could not be verified. Discard it to start over."; break;
        case IZ_TRANSFER_NO_SPACE: code = "507 Insufficient Storage"; message = "Not enough free space on the SD card."; break;
        case IZ_TRANSFER_FILE_LIMIT: code = "413 Content Too Large"; message = "This archive exceeds the filesystem's single-file limit. FAT32 requires archives smaller than 4 GiB."; break;
        default: break;
    }
    respond(client, code, "text/plain", message);
}

// Keep the title, progress and reason together on preflight failures.
// A pending job still owns its filename and cancel button.
static void preflight_state(IzTransfer *transfer, const Upload *upload, IzTransferStatus status) {
    if (!atomic_load(&transfer->job)) {
        set_filename(transfer, upload ? upload->name : "");
        atomic_store(&transfer->received, 0);
        atomic_store(&transfer->total, 0);
        atomic_store(&transfer->status, status);
    }
    if (upload) queue_result(transfer, upload, status);
}

static void receive_queue(IzTransfer *transfer, int client, size_t length, const char *initial, size_t initial_size) {
    char *body = malloc(length + 1);
    IzTransferQueue *queue = calloc(1, sizeof *queue);
    if (!body || !queue) {
        free(body); free(queue);
        respond(client, "503 Service Unavailable", "text/plain", "Could not read the file queue.");
        return;
    }
    memcpy(body, initial, initial_size);
    size_t have = initial_size;
    const uint64_t deadline = monotonic_ms() + 8000;
    while (have < length) {
        const ssize_t bytes = receive(transfer, client, body + have, length - have, deadline, 0);
        if (bytes <= 0) break;
        have += (size_t)bytes;
    }
    bool valid = have == length && !memchr(body, 0, length);
    body[have] = 0;
    for (char *at = body; valid && *at;) {
        char *end = strchr(at, '\n'), *tab = strchr(at, '\t');
        if (!end || !tab || tab >= end || queue->count == IZ_TRANSFER_QUEUE_CAP) { valid = false; break; }
        *end = *tab = 0;
        IzTransferQueueItem *item = &queue->items[queue->count];
        valid = number(at, &item->size) && decode_name(tab + 1, item->name) &&
            allowed_for_receiver(transfer, item->name, item->size);
        for (unsigned i = 0; valid && i < queue->count; ++i)
            if (!strcasecmp(queue->items[i].name, item->name)) valid = false;
        if (valid) ++queue->count;
        at = end + 1;
    }
    if (valid && queue->count) {
        preflight_state(transfer, NULL, IZ_TRANSFER_READY);
        transfer->queue_draft = *queue;
        queue_publish(transfer);
        respond(client, "200 OK", "application/json", "{}");
    } else respond(client, "400 Bad Request", "text/plain", "Invalid file queue. Select up to 64 supported files.");
    free(queue); free(body);
}

static void handle_request(IzTransfer *transfer, SelectedJob *selection, int client) {
    char header[HEADER_CAP + 1];
    size_t have = 0, header_size = 0;
    const uint64_t deadline = monotonic_ms() + 8000;
    while (have < HEADER_CAP) {
        const ssize_t bytes = receive(transfer, client, header + have, HEADER_CAP - have, deadline, 0);
        if (bytes <= 0) return;
        have += (size_t)bytes;
        header[have] = 0;
        const char *end = strstr(header, "\r\n\r\n");
        if (end) {
            header_size = (size_t)(end - header) + 4;
            break;
        }
        if (memchr(header, 0, have)) break;
    }
    char *line_end = header_size ? strstr(header, "\r\n") : NULL;
    if (!line_end) {
        respond(client, "400 Bad Request", "text/plain", "Invalid HTTP headers.");
        return;
    }
    *line_end = 0;
    if (!strcmp(header, "GET / HTTP/1.1") || !strcmp(header, "GET / HTTP/1.0")) {
        respond(client, "200 OK", "text/html; charset=utf-8", page);
        return;
    }
    if (transfer->logo_size && (!strcmp(header, "GET /brand.png HTTP/1.1") ||
                                !strcmp(header, "GET /brand.png HTTP/1.0"))) {
        respond_bytes(client, "200 OK", "image/png", (const char *)transfer->logo, transfer->logo_size);
        return;
    }
    if (!strcmp(header, "GET /config HTTP/1.1") || !strcmp(header, "GET /config HTTP/1.0")) {
        // Escape JSON control characters; the page displays game titles as textContent.
        char body[4096], *at = body;
        at += sprintf(at, "{\"mods\":%s,\"destination\":\"", transfer->mods ? "true" : "false");
        char installed[PATH_CAP];
        const char *directory = transfer->directory;
        if (transfer->mods) {
            const char *end = strrchr(directory, '/');
            if (end && !strcmp(end, "/downloads")) {
                snprintf(installed, sizeof installed, "%.*s/mods", (int)(end - directory), directory);
                directory = installed;
            }
        }
        const char *values[] = {transfer->destination, directory};
        for (unsigned i = 0; i < 2; ++i) {
            if (i) at += sprintf(at, "\",\"directory\":\"");
            for (const unsigned char *p = (const unsigned char *)values[i]; *p; ++p) {
                if (*p < 32 || *p == '"' || *p == '\\') at += sprintf(at, "\\u%04x", *p);
                else *at++ = (char)*p;
            }
        }
        strcpy(at, "\"}");
        respond(client, "200 OK", "application/json; charset=utf-8", body);
        return;
    }
    const bool sending = !strcmp(header, "POST /upload HTTP/1.1") || !strcmp(header, "POST /upload HTTP/1.0");
    const bool lookup = !strcmp(header, "POST /resume HTTP/1.1") || !strcmp(header, "POST /resume HTTP/1.0");
    const bool discard = !strcmp(header, "POST /discard HTTP/1.1") || !strcmp(header, "POST /discard HTTP/1.0");
    const bool queue = !strcmp(header, "POST /queue HTTP/1.1") || !strcmp(header, "POST /queue HTTP/1.0");
    if (!sending && !lookup && !discard && !queue) {
        respond(client, "404 Not Found", "text/plain", "Unknown path.");
        return;
    }
    Upload upload = {0};
    const size_t initial = have - header_size;
    if (!(queue ? parse_fields(line_end + 2, &upload, false, true) : parse_upload(line_end + 2, &upload, sending)) ||
        initial > upload.length) {
        respond(client, "400 Bad Request", "text/plain", transfer->mods ?
            "Select a ZIP or 7z mod archive for the selected game." : "Select a .nup, .nsp, .nsz or .xci file.");
        return;
    }
    if (!queue && !allowed_for_receiver(transfer, upload.name, upload.size)) {
        respond(client, "400 Bad Request", "text/plain", transfer->mods ?
            "Select a ZIP or 7z mod archive for the selected game." : "Select a NUP, NSP, NSZ or XCI game file.");
        return;
    }
    if (transfer->attempts >= 8) {
        respond(client, "403 Forbidden", "text/plain", "Stop and reopen Transfers on the console for a new code.");
        return;
    }
    if (!upload.code || strcmp(upload.code, transfer->code)) {
        if (++transfer->attempts >= 8) atomic_store(&transfer->status, IZ_TRANSFER_LOCKED);
        respond(client, "403 Forbidden", "text/plain", "Incorrect transfer code.");
        return;
    }
    transfer->attempts = 0;
    if (queue) {
        receive_queue(transfer, client, (size_t)upload.length, header + header_size, initial);
        return;
    }
    if (upload.size > IZ_TRANSFER_AUTO_PART * NUP_PART_LIMIT) {
        respond(client, "413 Content Too Large", "text/plain", "This file would need too many parts.");
        return;
    }
    Output out = {0};
    if (discard) {
        if (stage_path(&out, transfer->directory, upload.name, upload.size, upload.key) &&
            cancel_job(transfer, selection, &out) == IZ_TRANSFER_CANCELLED) {
            queue_result(transfer, &upload, IZ_TRANSFER_CANCELLED);
            respond(client, "200 OK", "application/json", "{}");
        } else {
            upload_reply(client, IZ_TRANSFER_DISK_ERROR, transfer->mods);
        }
        return;
    }
    const JobState job = load_job(&out, &upload, transfer->directory);
    IzTransferStatus destination;
    switch (job) {
        case JOB_NEW: destination = new_destination(transfer, &upload, &out); break;
        case JOB_SAVED: destination = destination_status(transfer, &out); break;
        case JOB_IO_ERROR: destination = out.read_error ? IZ_TRANSFER_READ_ERROR : IZ_TRANSFER_DISK_ERROR; break;
        default: destination = IZ_TRANSFER_RESUME_ERROR; break;
    }
    if (destination != IZ_TRANSFER_READY) {
        preflight_state(transfer, &upload, destination);
        upload_reply(client, destination, transfer->mods);
        return;
    }
    if (lookup) {
        char body[96];
        snprintf(body, sizeof(body), "{\"offset\":%" PRIu64 ",\"tail\":\"%08" PRIx32 "\"}", out.offset, out.tail);
        respond(client, "200 OK", "application/json", body);
        return;
    }
    if (job == JOB_NEW && transfer->part_size && upload.size > transfer->part_size * NUP_PART_LIMIT) {
        preflight_state(transfer, &upload, IZ_TRANSFER_FILE_LIMIT);
        respond(client, "413 Content Too Large", "text/plain", "This file would need too many parts with the configured size.");
        return;
    }
    if (upload.offset != out.offset) {
        preflight_state(transfer, &upload, IZ_TRANSFER_RESUME_ERROR);
        respond(client, "409 Conflict", "text/plain", "The saved position changed. Select the same file to resume.");
        return;
    }
    const char interim[] = "HTTP/1.1 100 Continue\r\n\r\n";
    if (upload.expect && !send_all(client, interim, sizeof(interim) - 1)) return;
    set_filename(transfer, upload.name);
    for (unsigned i = 0; i < sizeof transfer->install_message; ++i) atomic_store(&transfer->install_message[i], 0);
    atomic_store(&transfer->received, out.offset);
    atomic_store(&transfer->total, upload.size);
    select_job(transfer, selection, out.staging);
    queue_state(transfer, upload.name, upload.size, IZ_QUEUE_RECEIVING, IZ_TRANSFER_RECEIVING);
    atomic_store(&transfer->status, IZ_TRANSFER_RECEIVING);
    IzTransferStatus result = write_upload(transfer, client, &upload, &out, job, selection->id,
                                          (const unsigned char *)header + header_size, initial);
    const IzTransferCommand command = take_command(transfer, selection);
    if (result == IZ_TRANSFER_DONE || result == IZ_TRANSFER_SPLIT) select_job(transfer, selection, "");
    else if (command == IZ_TRANSFER_CANCEL) result = cancel_job(transfer, selection, &out);
    else if (path_available(out.staging)) select_job(transfer, selection, "");
    char install_error[256] = "";
    if (result == IZ_TRANSFER_DONE && transfer->mods && transfer->install_mod && !stopped(transfer)) {
        queue_state(transfer, upload.name, upload.size, IZ_QUEUE_INSTALLING, IZ_TRANSFER_INSTALLING);
        atomic_store(&transfer->bytes_per_second, 0);
        atomic_store(&transfer->seconds_left, UINT64_MAX);
        atomic_store(&transfer->status, IZ_TRANSFER_INSTALLING);
        result = transfer->install_mod(transfer->install_context, upload.name, install_error, sizeof install_error) ?
            IZ_TRANSFER_INSTALLED : IZ_TRANSFER_INSTALL_ERROR;
        if (result == IZ_TRANSFER_INSTALL_ERROR && !install_error[0])
            strcpy(install_error, "Installation failed. Open Mods to retry.");
        for (unsigned i = 0; i < sizeof transfer->install_message; ++i)
            atomic_store(&transfer->install_message[i], (unsigned char)install_error[i]);
    }
    queue_result(transfer, &upload, result);
    atomic_store(&transfer->bytes_per_second, 0);
    atomic_store(&transfer->seconds_left, UINT64_MAX);
    if (result != IZ_TRANSFER_CANCELLED) {
        atomic_store(&transfer->status, result);
        if (!selection->staging[0]) update_pending(transfer, selection);
    }
    if (!stopped(transfer)) {
        if (result == IZ_TRANSFER_INSTALL_ERROR) {
            char detail[320];
            snprintf(detail, sizeof detail, "Archive saved. %s", install_error);
            respond(client, "422 Unprocessable Content", "text/plain", detail);
        }
        else upload_reply(client, result, transfer->mods);
    }
}

static void close_client(const IzTransfer *transfer, int client) {
    if (!shutdown(client, SHUT_WR)) {
        // Give the client time to read an early error while its upload is still in flight.
        char buffer[2048];
        const uint64_t deadline = monotonic_ms() + 200;
        for (unsigned i = 0; i < 16; ++i)
            if (receive(transfer, client, buffer, sizeof(buffer), deadline, 0) <= 0) break;
    }
    close(client);
}

static void receiver_init(IzTransfer *transfer,const char *directory,unsigned split_mib,uint64_t random,int fd) {
    transfer->usb=BR_RX_HTTP;
    transfer->usb_read=NULL;
    transfer->usb_source=NULL;
    transfer->usb_nonce=random;
    transfer->accept_file=NULL;
    atomic_init(&transfer->usb_ended,false);
    for (size_t i=0;i<sizeof transfer->usb_note;++i) atomic_init(&transfer->usb_note[i],0);
    transfer->directory = directory;
    transfer->mods = false;
    strcpy(transfer->destination, "SD:/Games/");
    transfer->logo = NULL;
    transfer->logo_size = 0;
    transfer->install_mod = NULL;
    transfer->install_context = NULL;
    for (unsigned i = 0; i < sizeof transfer->install_message; ++i) atomic_init(&transfer->install_message[i], 0);
    transfer->listener = fd;
    transfer->part_size = (uint64_t)split_mib << 20;
    transfer->attempts = 0;
    snprintf(transfer->code, sizeof(transfer->code), "%04u", (unsigned)(random % 10000));
    atomic_init(&transfer->stop, false);
    atomic_init(&transfer->limit_mib,0);
    atomic_init(&transfer->status, IZ_TRANSFER_READY);
    atomic_init(&transfer->received, 0);
    atomic_init(&transfer->total, 0);
    atomic_init(&transfer->pending, 0);
    atomic_init(&transfer->completed, 0);
    atomic_init(&transfer->completed_bytes[0], 0);
    atomic_init(&transfer->completed_bytes[1], 0);
    atomic_init(&transfer->job, 0);
    atomic_init(&transfer->command, 0);
    atomic_init(&transfer->bytes_per_second, 0);
    atomic_init(&transfer->seconds_left, UINT64_MAX);
    atomic_init(&transfer->rate_updated_ms, 0);
    memset(&transfer->queue_draft, 0, sizeof transfer->queue_draft);
    atomic_init(&transfer->queue_revision, 0);
    for (size_t i = 0; i < sizeof transfer->queue_draft; ++i) atomic_init(&transfer->queue_bytes[i], 0);
    for (unsigned i = 0; i < NAME_CAP; ++i) atomic_init(&transfer->filename[i], 0);
}

#if defined(__SWITCH__) || defined(BR_MTP_TEST)
#include "usb_receive.inc"
#endif

bool iz_transfer_open(IzTransfer *transfer, const char *directory, uint32_t address, uint16_t port,
                      unsigned split_mib, uint64_t random) {
    if (!directory || strlen(directory) >= PATH_CAP || !address || split_mib > IZ_SPLIT_MAX_MIB) return false;
    struct stat status;
    if (mkdir(directory, 0777) && (errno != EEXIST || stat(directory, &status) || !S_ISDIR(status.st_mode)))
        return false;
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    const int reuse = 1, receive_buffer = 256 * 1024;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &receive_buffer, sizeof(receive_buffer));
    const struct sockaddr_in local = {.sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = address};
    if (bind(fd, (const struct sockaddr *)&local, sizeof(local)) || listen(fd, 2)) {
        close(fd);
        return false;
    }
    receiver_init(transfer,directory,split_mib,random,fd);
    return true;
}

bool iz_transfer_open_mods(IzTransfer *transfer, const char *directory, const char *game,
                           uint32_t address, uint16_t port, uint64_t random) {
    // The selected game's inbox must be an ordinary directory, never a symlink into saves.
    char parent[PATH_CAP];
    const int n = snprintf(parent, sizeof parent, "%s", directory);
    if (n <= 0 || (size_t)n >= sizeof parent) return false;
    char *leaf = strrchr(parent, '/');
    if (!leaf || strcmp(leaf, "/downloads")) return false;
    *leaf = 0;
    struct stat st;
    if (!iz_game_layout_prepare(parent) || lstat(parent, &st) || !S_ISDIR(st.st_mode) ||
        (mkdir(directory, 0777) && errno != EEXIST) || lstat(directory, &st) || !S_ISDIR(st.st_mode)) return false;
    if (!iz_transfer_open(transfer, directory, address, port, 0, random)) return false;
    transfer->mods = true;
    snprintf(transfer->destination, sizeof transfer->destination, "%s", game);
    return true;
}

void iz_transfer_run(void *arg) {
    IzTransfer *transfer = arg;
    SelectedJob selection = {0};
    update_pending(transfer, &selection);
    struct pollfd listener = {.fd = transfer->listener, .events = POLLIN};
    while (!stopped(transfer)) {
        const IzTransferCommand command = take_command(transfer, &selection);
        if (command == IZ_TRANSFER_CANCEL) {
            Output out = {0};
            strcpy(out.staging, selection.staging);
            if (cancel_job(transfer, &selection, &out) != IZ_TRANSFER_CANCELLED)
                atomic_store(&transfer->status, IZ_TRANSFER_DISK_ERROR);
        } else if (command == IZ_TRANSFER_NEXT) update_pending(transfer, &selection);
        const int ready = poll(&listener, 1, 150);
        if (ready == 0 || (ready < 0 && errno == EINTR)) continue;
        if (ready < 0 || !(listener.revents & POLLIN)) break;
        const int client = accept(listener.fd, NULL, NULL);
        if (client < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK || errno == ECONNABORTED) continue;
            break;
        }
        const struct timeval timeout = {.tv_sec = 2};
        setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        handle_request(transfer, &selection, client);
        close_client(transfer, client);
    }
    if (!stopped(transfer)) atomic_store(&transfer->status, IZ_TRANSFER_NETWORK_ERROR);
}

void iz_transfer_close(IzTransfer *transfer) {
    if (transfer->listener>=0) close(transfer->listener);
    transfer->listener=-1;
}
