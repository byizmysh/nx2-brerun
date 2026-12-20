#include "bridge.h"
#include "archive_work.h"
#include "direct_metadata.h"
#include "game_kind.h"
#include "nup_work.h"
#include "prepared_state.h"
#include "switch_archive.h"
#include "upstream/extract.h"

extern "C" {
#include "../romfs_header.h"
#include "../settings.h"
}

#include <algorithm>
#include <charconv>
#include <cerrno>
#include <cctype>
#include <cstdio>
#include <memory>
#include <mutex>
#include <set>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __SWITCH__
#include <switch.h>
#else
#include <linux/fs.h>
#include <sys/syscall.h>
#endif

namespace {
std::mutex nup_damage_mutex;
std::set<std::string, std::less<>> unrecorded_nup_damage;


bool file_exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool directory_exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool preparation_record_matches(const std::string& path) {
    struct stat before{}, after{};
    if (lstat(path.c_str(), &before) || !S_ISREG(before.st_mode) ||
        before.st_size != static_cast<off_t>(sizeof(IZ_PREPARE_RECORD) - 1)) return false;
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    if (fstat(fd, &after) || after.st_dev != before.st_dev || after.st_ino != before.st_ino ||
        !S_ISREG(after.st_mode) || after.st_size != before.st_size) {
        close(fd);
        return false;
    }
    FILE* file = fdopen(fd, "rb");
    if (!file) { close(fd); return false; }
    char record[sizeof(IZ_PREPARE_RECORD)]{};
    const bool match = std::fread(record, 1, sizeof(record) - 1, file) == sizeof(record) - 1 &&
        !std::memcmp(record, IZ_PREPARE_RECORD, sizeof(record) - 1) &&
        std::fgetc(file) == EOF && !std::ferror(file);
    return !std::fclose(file) && match;
}

bool published_preparation(const std::string& root) {
    struct stat status{};
    const std::string intent = root + "/" IZ_PREPARE_INTENT_NAME;
    const std::string ready = root + "/" IZ_PREPARE_READY_NAME;
    if (lstat(intent.c_str(), &status)) {
        if (errno != ENOENT) return false;
        return lstat(ready.c_str(), &status) && errno == ENOENT; // Pre-v2 folders remain readable.
    }
    if (!preparation_record_matches(intent)) return false;
    return preparation_record_matches(ready);
}

// A FAT32 concatenation file may appear as a regular file or as a physical
// directory of parts depending on the producer and its archive attribute.
bool read_image(const std::string& path, IzLayeredMetadata* out) {
    struct stat st;
    if (lstat(path.c_str(), &st)) return errno == ENOENT;
    if (S_ISREG(st.st_mode)) {
        if (st.st_size <= 0) return false;
        out->bytes = static_cast<uint64_t>(st.st_size);
        return true;
    }
    if (!S_ISDIR(st.st_mode)) return false;
    DIR* dir = opendir(path.c_str());
    if (!dir) return false;
    uint64_t seen = 0, bytes = 0;
    unsigned count = 0, highest = 0;
    bool ok = true;
    for (;;) {
        errno = 0;
        const dirent* row = readdir(dir);
        if (!row) { ok = errno == 0; break; }
        const char* name = row->d_name;
        if (!std::strcmp(name, ".") || !std::strcmp(name, "..")) continue;
        if (std::strlen(name) != 2 || name[0] < '0' || name[0] > '9' || name[1] < '0' || name[1] > '9') {
            ok = false; break;
        }
        const unsigned part = unsigned(name[0] - '0') * 10 + unsigned(name[1] - '0');
        if (part >= 64 || (seen & (UINT64_C(1) << part)) ||
            lstat((path + '/' + name).c_str(), &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
            static_cast<uint64_t>(st.st_size) > INT64_MAX - bytes) {
            ok = false; break;
        }
        seen |= UINT64_C(1) << part;
        ++count;
        highest = std::max(highest, part);
        bytes += static_cast<uint64_t>(st.st_size);
    }
    if (closedir(dir) || !ok || !count || highest + 1 != count) return false;
    out->bytes = bytes;
    out->romfs_parts = count;
    return true;
}

bool image_header_fits(const std::string& path, const IzLayeredMetadata& image) {
    unsigned char header[80];
    size_t used = 0;
    for (unsigned i = 0; used < sizeof header && i < std::max(1u, image.romfs_parts); ++i) {
        char leaf[16]{};
        if (image.romfs_parts) std::snprintf(leaf, sizeof leaf, "/%02u", i);
        const int fd = open((path + leaf).c_str(), O_RDONLY | O_NOFOLLOW);
        if (fd < 0) return false;
        FILE* file = fdopen(fd, "rb");
        if (!file) { close(fd); return false; }
        struct stat st{};
        bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 0;
        if (ok) {
            const size_t count = std::min<uint64_t>(static_cast<uint64_t>(st.st_size), sizeof header - used);
            ok = std::fread(header + used, 1, count, file) == count && !std::ferror(file);
            used += count;
        }
        if (std::fclose(file) || !ok) return false;
    }
    return used == sizeof header && romfs_image_fits(header, image.bytes);
}

uint32_t read32(const uint8_t* bytes) {
    return bytes[0] | uint32_t(bytes[1]) << 8 | uint32_t(bytes[2]) << 16 | uint32_t(bytes[3]) << 24;
}

uint64_t read64(const uint8_t* bytes) {
    return read32(bytes) | uint64_t(read32(bytes + 4)) << 32;
}

std::string title_update(const std::string& path, uint64_t title) {
    if (!title || iz_archive_kind(path.c_str(), nullptr) != IZ_ARCHIVE_NSP) return {};
    const std::string parent = path.substr(0, path.rfind('/') + 1);
    DIR* folder = opendir(parent.c_str());
    if (!folder) return {};
    char tag[24];
    std::snprintf(tag, sizeof(tag), "[%016llx]", static_cast<unsigned long long>((title & ~0xfffull) | 0x800));
    std::string chosen;
    uint64_t chosen_version = 0;
    while (dirent* row = readdir(folder)) {
        const std::string name = row->d_name;
        std::string normalized = name;
        for (char& ch : normalized) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (iz_archive_kind(name.c_str(), nullptr) != IZ_ARCHIVE_NSP || !iz_archive_first(name.c_str()) ||
            normalized.find(tag) == std::string::npos) continue;
        const std::string candidate = parent + name;
        if (candidate == path || !file_exists(candidate)) continue;
        const size_t ver = normalized.find("[v");
        const uint64_t version = ver != std::string::npos ? std::strtoull(normalized.c_str() + ver + 2, nullptr, 10) : 0;
        if (chosen.empty() || version > chosen_version || (version == chosen_version && candidate > chosen)) {
            chosen = candidate;
            chosen_version = version;
        }
    }
    closedir(folder);
    return chosen;
}

uint64_t tree_size(const std::string& root, unsigned depth) {
    if (!depth) return 0;
    struct stat st;
    if (stat(root.c_str(), &st)) return 0;
    if (S_ISREG(st.st_mode)) return st.st_size > 0 ? static_cast<uint64_t>(st.st_size) : 0;
    if (!S_ISDIR(st.st_mode)) return 0;
    DIR* dir = opendir(root.c_str());
    if (!dir) return 0;
    uint64_t bytes = 0;
    while (dirent* row = readdir(dir)) {
        if (!std::strcmp(row->d_name, ".") || !std::strcmp(row->d_name, "..")) continue;
        bytes += tree_size(root + '/' + row->d_name, depth - 1);
    }
    closedir(dir);
    return bytes;
}

bool nup_work_bytes(const std::string& path, unsigned depth, uint64_t& bytes) {
    if (!depth) return false;
    struct stat st{};
    if (lstat(path.c_str(), &st)) return false;
    if (S_ISREG(st.st_mode)) {
        if (st.st_size < 0 || static_cast<uint64_t>(st.st_size) > UINT64_MAX - bytes) return false;
        bytes += static_cast<uint64_t>(st.st_size);
        return true;
    }
    if (!S_ISDIR(st.st_mode)) return false;
    DIR* dir = opendir(path.c_str());
    if (!dir) return false;
    bool ok = true;
    while (ok) {
        errno = 0;
        const dirent* row = readdir(dir);
        if (!row) { if (errno) ok = false; break; }
        if (!std::strcmp(row->d_name, ".") || !std::strcmp(row->d_name, "..")) continue;
        ok = nup_work_bytes(path + '/' + row->d_name, depth - 1, bytes);
    }
    if (closedir(dir)) ok = false;
    return ok;
}

bool nup_work_orphans(const std::string& into, IzNupOrphan& result) {
    result = {};
    const size_t slash = into.find_last_of('/');
    if (slash == std::string::npos || slash + 1 == into.size()) return false;
    const std::string parent = into.substr(0, slash), prefix = IzNupWork::prefix(into);
    DIR* dir = opendir(parent.c_str());
    if (!dir) return false;
    bool ok = true;
    while (ok) {
        errno = 0;
        const dirent* row = readdir(dir);
        if (!row) { if (errno) ok = false; break; }
        if (std::strncmp(row->d_name, prefix.c_str(), prefix.size())) continue;
        const std::string work = parent + '/' + row->d_name;
        if (!result.present) std::snprintf(result.path, sizeof result.path, "%s", work.c_str());
        result.present = true;
        ++result.count;
        struct stat st{};
        if (lstat(work.c_str(), &st) || !S_ISDIR(st.st_mode)) { result.verified = false; continue; }
        const std::string marker = work + '/' + IzNupWork::receipt_name;
        if (lstat(marker.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_size != sizeof(IzNupWork::Receipt)) {
            result.verified = false;
            continue;
        }
        IzNupWork::Receipt receipt{};
        FILE* file = std::fopen(marker.c_str(), "rb");
        const bool read = file && std::fread(&receipt, 1, sizeof receipt, file) == sizeof receipt &&
            std::fgetc(file) == EOF && !std::ferror(file);
        const bool closed = file && std::fclose(file) == 0;
        if (!read || !closed || !IzNupWork::valid(receipt, into)) { result.verified = false; continue; }
        uint64_t bytes = 0;
        if (!nup_work_bytes(work, 24, bytes) || bytes > UINT64_MAX - result.bytes) {
            result.verified = false;
            continue;
        }
        result.bytes += bytes;
        if (result.count == 1) result.verified = true;
    }
    if (closedir(dir)) ok = false;
    if (result.count != 1) result.verified = false;
    return ok;
}

// NUP work is moved aside, never automatically deleted. This avoids relying
// on libc's unsupported openat/unlinkat implementations on this console.
bool read_nup_receipt(const std::string& work, const std::string& into, uint64_t title,
                      IzNupWork::Receipt& receipt) {
    const std::string marker = work + '/' + IzNupWork::receipt_name;
    const int fd = open(marker.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st{};
    bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size == sizeof receipt;
    size_t done = 0;
    unsigned char* data = reinterpret_cast<unsigned char*>(&receipt);
    while (ok && done < sizeof receipt) {
        const ssize_t n = read(fd, data + done, sizeof receipt - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) ok = false;
        else done += static_cast<size_t>(n);
    }
    return !close(fd) && ok && IzNupWork::valid(receipt, into) && receipt.title == title;
}

bool nup_receipt_matches(const std::string& work, const std::string& source,
                         const std::string& into, uint64_t title) {
    IzNupWork::Receipt receipt{};
    return read_nup_receipt(work, into, title, receipt) && source == receipt.source;
}

bool nup_no_replace_move(const std::string& from, const std::string& to) {
#ifdef __SWITCH__
    if (from.compare(0, 6, "sdmc:/") || to.compare(0, 6, "sdmc:/")) return false;
    FsFileSystem* card = fsdevGetDeviceFileSystem("sdmc");
    return card && R_SUCCEEDED(fsFsRenameDirectory(card, from.c_str() + 5, to.c_str() + 5));
#else
#ifdef SYS_renameat2
    return syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0;
#else
    return false;
#endif
#endif
}

bool nup_preflight(const char* source, const char* destination, uint64_t title,
                   std::vector<Nup::Part>& parts, uint64_t& needed, std::string& error,
                   IzNupCancel cancelled, void* context) {
    const auto stopped = [&]() {
        if (!cancelled || !cancelled(context)) return false;
        error = "NUP check cancelled.";
        return true;
    };
    if (stopped()) return false;
    if (!source || !*source || !destination || !*destination || !title) {
        error = "Choose a NUP game and its destination before preparing it.";
        return false;
    }
    const std::string from(source), into(destination);
    const size_t source_slash = from.find_last_of('/'), target_slash = into.find_last_of('/');
    if (source_slash == std::string::npos || source_slash + 1 == from.size() ||
        target_slash == std::string::npos || target_slash + 1 == into.size()) {
        error = "The NUP source or destination path is incomplete.";
        return false;
    }
    const std::string parent = into.substr(0, target_slash);
    struct stat st{};
    if (lstat(from.c_str(), &st) || (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))) {
        error = "The NUP source is missing or is not a regular file or parts folder.";
        return false;
    }
    const bool folder = S_ISDIR(st.st_mode);
    if ((folder && into.compare(0, from.size() + 1, from + '/') == 0) ||
        lstat(parent.c_str(), &st) || !S_ISDIR(st.st_mode)) {
        error = "The destination must be an existing folder outside the NUP source.";
        return false;
    }
    if (!lstat(into.c_str(), &st) || errno != ENOENT) {
        error = "The prepared game folder already exists or could not be checked. Its contents were kept.";
        return false;
    }
    IzNupOrphan orphan{};
    if (!nup_work_orphans(into, orphan)) {
        error = "Could not check earlier NUP preparation work beside the destination.";
        return false;
    }
    if (orphan.present) {
        if (orphan.verified) {
            error = "An unfinished NUP preparation contains " + std::to_string(orphan.bytes) +
                " bytes of files at " + orphan.path + ". Inspect it before explicitly cleaning up.";
        } else {
            error = "A temporary NUP folder has an unreadable or incomplete receipt at " +
                std::string(orphan.path) + ". Its contents were kept for inspection.";
        }
        return false;
    }
    if (stopped()) return false;
    Nup::Found found;
    const int count = Nup::Entry(from.substr(0, source_slash), from.substr(source_slash + 1), folder, found);
    if (count < 1 || found.parts.size() != static_cast<size_t>(count)) {
        error = "The NUP is incomplete or its first part could not be found.";
        return false;
    }
    for (const Nup::Part& part : found.parts) {
        if (stopped()) return false;
        if (lstat(part.path.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
            static_cast<uint64_t>(st.st_size) != part.size) {
            error = "The NUP parts changed or cannot be read.";
            return false;
        }
    }
    Nup::Info info;
    if (!Nup::Read(found.parts, info, error)) return false;
    if (!info.title_id || info.title_id != title) {
        error = "The NUP title ID does not match the selected game.";
        return false;
    }
    if (!IzNupWork::version_name_matches(into, title, info.index_digest)) {
        error = "The NUP changed since preparation was selected. Reopen the game and retry.";
        return false;
    }
    if (stopped()) return false;
    if (!needed && (!Extract::NupSize(found.parts, needed, error, cancelled, context) || !needed)) {
        if (error.empty()) error = "Could not calculate the prepared game's size.";
        return false;
    }
    if (stopped()) return false;
    uint64_t free = 0;
    constexpr uint64_t reserve = UINT64_C(16) << 20;
    if (!Extract::QueryFreeSpace(parent, free)) {
        error = "Could not check free space on the destination card.";
        return false;
    }
    if (needed > free || free - needed < reserve) {
        error = "Not enough free space to prepare the NUP and keep the original.";
        return false;
    }
    parts = std::move(found.parts);
    return true;
}

}

// Native imports may use an ordinary kaiHEN part directory, without the FAT archive attribute.
extern "C" bool iz_layered_split_image(const char* path, uint64_t* size) {
    IzLayeredMetadata image{};
    if (!read_image(path, &image) || !image.romfs_parts || !image_header_fits(path, image)) return false;
    *size = image.bytes;
    return true;
}

extern "C" bool iz_layered_check_romfs(const char* folder, const char* romfs_source,
                                      const IzLayeredMetadata* metadata) {
    if (!metadata->bytes) return !romfs_source;  // A loose romfs/ tree has no image header.
    const std::string path = romfs_source ? romfs_source : std::string(folder) + "/romfs.bin";
    return image_header_fits(path, *metadata);
}

static bool external_kind_matches(const IzExternalGame& game, int kind) {
    // An enhanced Switch 2 edition may retain the original Switch 1 Title ID.
    return game.kind == kind || (game.kind == 1 && kind == 3);
}

static bool external_direct_header(const char* line, uint64_t* title, int* kind, char name[128]) {
    const char* end = line + std::strcspn(line, "\r\n");
    auto id = std::from_chars(line, end, *title, 16);
    if (id.ec != std::errc() || id.ptr == end || *id.ptr != ' ') return false;
    const char* next = id.ptr;
    while (next < end && *next == ' ') ++next;
    auto parsed = std::from_chars(next, end, *kind);
    if (parsed.ec != std::errc() || (parsed.ptr != end && *parsed.ptr != ' ')) return false;
    next = parsed.ptr;
    while (next < end && *next == ' ') ++next;
    const size_t size = std::min<size_t>(end - next, 127);
    std::memcpy(name, next, size);
    name[size] = 0;
    return true;
}

static bool external_info_field(const char* key, const char* value, const IzExternalGame& game) {
    const bool title = !std::strcmp(key, "title_id"), kind = !std::strcmp(key, "kind");
    const bool borrowed = !std::strcmp(key, "borrow_romfs"), size = !std::strcmp(key, "romfs_size");
    const bool aspace = !std::strcmp(key, "aspace");
    if (!title && !kind && !borrowed && !size && !aspace && std::strcmp(key, "save") && std::strcmp(key, "journal"))
        return true;
    if (aspace && !std::strcmp(value, "-1")) return true;
    uint64_t number = 0;
    const char* end = value + std::strlen(value);
    const auto parsed = std::from_chars(value, end, number, title ? 16 : 10);
    if (parsed.ec != std::errc() || parsed.ptr != end) return false;
    if (title) return number == game.title;
    if (kind) return number <= 4 && external_kind_matches(game, static_cast<int>(number));
    if (borrowed) return number == 0;
    if (size) return number == game.image_bytes;
    return aspace ? number <= 7 : number <= INT64_MAX;
}

struct ExternalOptionFiles {
    struct File { bool present{}; uint64_t bytes{}; } info, direct;
    int error{};
};

static bool external_option_file(const char* name, bool directory, uint64_t bytes, void* context) {
    auto& files = *static_cast<ExternalOptionFiles*>(context);
    auto* entry = !std::strcmp(name, "info.txt") ? &files.info : !std::strcmp(name, "direct.txt") ? &files.direct : nullptr;
    if (!entry) return true;
    if (entry->present || directory || bytes > 64 * 1024) { files.error = EBADMSG; return false; }
    *entry = {true, bytes};
    return true;
}

extern "C" int iz_layered_external_options_metadata(const IzExternalSource* source, const IzExternalGame* game,
                                                    IzExternalOptions* out) {
    if (!source || !source->read || !source->list || !out || !game ||
        !std::memchr(game->folder, 0, sizeof game->folder) || !game->folder[0]) return EINVAL;
    *out = {};
    uint64_t actual_title;
    int actual_kind, flags = 0;
    int rc = iz_external_title(source, game->folder, game->npdm_bytes, &actual_title, &actual_kind, &flags);
    if (rc) return rc;
    if (actual_title != game->title || actual_kind != game->kind) return ESTALE;
    IzExternalOptions options{.kind = actual_kind, .aspace = -1};
    const std::string dir = std::string(game->folder) == "/" ? "" : game->folder;
    if (actual_kind == 4 && (actual_title >> 56) != 1) return EBADMSG;
    if (actual_kind == 4) options.aspace = (flags >> 1) & 7;
    ExternalOptionFiles files{};
    rc = source->list(source->ctx, game->folder, external_option_file, &files);
    if (files.error || rc) return files.error ? files.error : rc;
    bool kind_from_info = false;
    for (bool info : {true,false}) {
        const auto file = info ? files.info : files.direct;
        if (!file.present) continue;
        std::string contents(static_cast<size_t>(file.bytes), '\0');
        if (!contents.empty()) {
            rc = source->read(source->ctx, (dir + (info ? "/info.txt" : "/direct.txt")).c_str(),
                              file.bytes, 0, contents.data(), contents.size());
            if (rc) return rc;
            if (contents.find('\0') != std::string::npos) return EBADMSG;
        }
        if (!info) {
            uint64_t title = 0;
            int kind = 0;
            char name[128]{};
            if (!external_direct_header(contents.c_str(), &title, &kind, name) ||
                (title & ~UINT64_C(0xfff)) != game->title || !external_kind_matches(*game, kind) ||
                (kind_from_info && kind != options.kind)) return EBADMSG;
            options.kind = kind;
            if (!options.name[0]) std::memcpy(options.name, name, sizeof(name));
            continue;
        }
        for (size_t pos = 0; pos < contents.size();) {
            const size_t end = contents.find_first_of("\r\n", pos);
            const std::string line = contents.substr(pos, end == std::string::npos ? end : end - pos);
            const size_t equal = line.find('=');
            if (equal != std::string::npos) {
                const auto key = line.substr(0, equal);
                const char* value = line.c_str() + equal + 1;
                if (!external_info_field(key.c_str(), value, *game)) return EBADMSG;
                if (key == "kind") {
                    const int kind = std::atoi(value);
                    if (kind_from_info && options.kind != kind) return EBADMSG;
                    options.kind = kind;
                    kind_from_info = true;
                } else if (key == "title") std::snprintf(options.name, sizeof options.name, "%s", value);
                else if (key == "aspace" && actual_kind == 4 && std::atoi(value) >= 0 &&
                         options.aspace != std::atoi(value)) return EBADMSG;
            }
            if (end == std::string::npos) break;
            pos = end + 1;
        }
    }
    *out = options;
    return 0;
}

static bool read_game_contents(const char* path, const char* romfs_source, const IzExternalGame* external,
                               IzLayeredMetadata* result) {
    const std::string root(path);
    const std::string local_image = root + "/romfs.bin";
    const std::string image = romfs_source ? romfs_source : local_image;
    if (!file_exists(root + "/exefs/main") && !file_exists(root + "/exefs.nsp")) return false;
    *result = {};
    result->aspace = -1;
    if (external) {
        result->bytes = external->image_bytes;
        result->romfs_parts = external->parts;
    } else if (!read_image(image, result) || (!result->bytes && !directory_exists(root + "/romfs"))) return false;
    bool borrowed = false;
    bool has_expected_image = false, invalid_expected_image = false;
    uint64_t expected_image = 0;
    if (FILE* info = std::fopen((root + "/info.txt").c_str(), "r")) {
        char line[512];
        while (std::fgets(line, sizeof(line), info)) {
            line[std::strcspn(line, "\r\n")] = 0;
            char* value = std::strchr(line, '=');
            if (!value) continue;
            *value++ = 0;
            if (external && !external_info_field(line, value, *external)) {
                std::fclose(info);
                return false;
            }
            if (!std::strcmp(line, "title_id")) result->title = std::strtoull(value, nullptr, 16);
            else if (!std::strcmp(line, "kind")) result->kind = std::atoi(value);
            else if (!std::strcmp(line, "aspace")) result->aspace = std::atoi(value);
            else if (!std::strcmp(line, "save")) result->save = std::strtoull(value, nullptr, 10);
            else if (!std::strcmp(line, "journal")) result->journal = std::strtoull(value, nullptr, 10);
            else if (!std::strcmp(line, "title")) std::snprintf(result->name, sizeof(result->name), "%s", value);
            else if (!std::strcmp(line, "version")) std::snprintf(result->version, sizeof(result->version), "%s", value);
            else if (!std::strcmp(line, "nup_index")) {
                if (std::strlen(value) != 64 || std::strspn(value, "0123456789abcdef") != 64 ||
                    result->nup_index[0]) {
                    std::fclose(info);
                    return false;
                }
                std::memcpy(result->nup_index, value, sizeof result->nup_index);
            }
            else if (!std::strcmp(line, "borrow_romfs")) borrowed = !std::strcmp(value, "1");
            else if (!std::strcmp(line, "romfs_size")) {
                errno = 0;
                char* end = nullptr;
                const unsigned long long parsed = std::strtoull(value, &end, 10);
                if (has_expected_image || !*value || std::strspn(value, "0123456789") != std::strlen(value) ||
                    errno || !end || *end || !parsed) invalid_expected_image = true;
                else { has_expected_image = true; expected_image = parsed; }
            }
        }
        const bool ok = !std::ferror(info);
        std::fclose(info);
        if (external && !ok) return false;
    }
    if (invalid_expected_image || (has_expected_image && expected_image != result->bytes)) return false;
    if (borrowed != (romfs_source != nullptr)) return false;
    if (borrowed) {
        struct stat st;
        if (!result->bytes || !lstat(local_image.c_str(), &st) || errno != ENOENT) return false;
    }
    uint64_t program_id = 0;
    int direct_flags = -1;
    if (!result->title || external) {
        if (FILE* info = std::fopen((root + "/direct.txt").c_str(), "r")) {
            unsigned long long local_id = 0;
            uint64_t id = 0;
            char line[512];
            int kind = 0;
            char name[128]{};
            bool identified = false;
            if (std::fgets(line, sizeof(line), info)) {
                if (external) identified = external_direct_header(line, &id, &kind, name);
                else {
                    identified = std::sscanf(line, "%llx %d %127[^\r\n]", &local_id, &kind, name) >= 2;
                    id = local_id;
                }
            }
            if (external && (!identified || (id & ~UINT64_C(0xfff)) != external->title ||
                !external_kind_matches(*external, kind) || (result->kind && kind != result->kind))) {
                std::fclose(info);
                return false;
            }
            if (external && !result->kind) result->kind = kind;
            if (identified && !result->title) {
                result->title = id;
                result->kind = kind;
                std::snprintf(result->name, sizeof result->name, "%s", name);
            }
            IzDirectRequirements requirements;
            iz_read_direct_requirements(info, &requirements);
            if (!std::ferror(info)) {
                if (!external || requirements.save_bytes) result->save = requirements.save_bytes;
                if (!external || requirements.journal_bytes) result->journal = requirements.journal_bytes;
                direct_flags = requirements.flags;
                if (!external || requirements.aspace >= 0) result->aspace = requirements.aspace;
            }
            std::fclose(info);
        }
    }
    if (FILE* npdm = std::fopen((root + "/exefs/main.npdm").c_str(), "rb")) {
        uint8_t meta[0x80], aci[0x18];
        bool valid_meta = std::fread(meta, 1, sizeof(meta), npdm) == sizeof(meta) && !std::memcmp(meta, "META", 4);
        if (external) {
            struct stat st{};
            uint32_t offset = valid_meta ? read32(meta + 0x70) : 0;
            uint32_t length = valid_meta ? read32(meta + 0x74) : 0;
            bool valid = valid_meta && !fstat(fileno(npdm), &st) && S_ISREG(st.st_mode) && st.st_size >= 0 &&
                static_cast<uint64_t>(st.st_size) == external->npdm_bytes &&
                offset >= sizeof meta && offset <= external->npdm_bytes &&
                length >= sizeof aci && length <= external->npdm_bytes - offset &&
                !std::fseek(npdm, offset, SEEK_SET) && std::fread(aci, 1, sizeof aci, npdm) == sizeof aci &&
                !std::memcmp(aci, "ACI0", 4) && (read64(aci + 16) & ~UINT64_C(0xfff)) == external->title;
            if (valid) {
                const int kind = !(meta[0x0c] & 1) ? 4 : external->title >> 56 == 4 ? 2 : 1;
                const int aspace = (meta[0x0c] >> 1) & 7;
                valid = kind == external->kind && (kind != 4 || external->title >> 56 == 1) &&
                    (!result->kind || external_kind_matches(*external, result->kind)) &&
                    (kind != 4 || result->aspace < 0 || result->aspace == aspace) &&
                    (direct_flags < 0 || (direct_flags & 1) == (meta[0x0c] & 1));
                if (!result->kind) result->kind = kind;
                if (kind == 4) result->aspace = aspace;
                result->title = external->title;
            }
            if (!valid) { std::fclose(npdm); return false; }
        } else if (valid_meta) {
            if (!(meta[0x0c] & 1)) {
                result->kind = 4;
                result->aspace = (meta[0x0c] >> 1) & 7;
            }
            const uint32_t offset = read32(meta + 0x70), length = read32(meta + 0x74);
            struct stat st{};
            if ((!result->title || result->nup_index[0]) && offset >= sizeof meta &&
                length >= sizeof aci && !fstat(fileno(npdm), &st) &&
                st.st_size >= 0 && uint64_t(offset) + length <= uint64_t(st.st_size) &&
                !std::fseek(npdm, offset, SEEK_SET) && std::fread(aci, 1, sizeof aci, npdm) == sizeof aci &&
                !std::memcmp(aci, "ACI0", 4)) program_id = read64(aci + 0x10);
            if (!result->title) result->title = program_id;
        }
        std::fclose(npdm);
    } else if (external) return false;
    else if (errno == ENOENT && direct_flags >= 0 && !(direct_flags & 1)) result->kind = 4;
    result->title &= ~0xfffull;
    // Correct stale NUP metadata in memory, without changing its receipt or files.
    if (!external && result->nup_index[0] && (result->title >> 56 == 4 || result->title >> 56 == 1))
        result->kind = iz_game_kind(result->kind == 4, result->title, program_id, false, result->kind == 3);
    if (result->kind < 1 || result->kind > 4)
        result->kind = (result->title >> 56) == 4 ? 2 : 1;
    return true;
}

static bool read_game_folder(const char* path, const char* romfs_source, const IzExternalGame* external,
                             IzLayeredMetadata* result) {
    return published_preparation(path) && read_game_contents(path, romfs_source, external, result);
}

extern "C" bool iz_layered_switch_folder(const char* path, const char* romfs_source, IzLayeredMetadata* result) {
    return read_game_folder(path, romfs_source, nullptr, result);
}

extern "C" bool iz_layered_external_folder(const char* cache, const IzExternalGame* game, IzLayeredMetadata* result) {
    if (!cache || !game || !result || !game->image_bytes || !game->title || (game->title & 0xfff) ||
        (game->title >> 56 != 1 && game->title >> 56 != 4)) return false;
    const std::string root(cache);
    struct stat st{};
    // Only the small metadata is read here. The worker verifies the entire cached generation.
    for (const char* leaf : {"/info.txt", "/direct.txt"}) {
        if (lstat((root + leaf).c_str(), &st)) {
            if (errno != ENOENT) return false;
        } else if (!S_ISREG(st.st_mode) || st.st_size < 0 || st.st_size > 64 * 1024) return false;
    }
    if (!read_game_folder(cache, nullptr, game, result)) return false;
    if (FILE* control = std::fopen((root + "/control.nacp").c_str(), "rb")) {
        uint8_t sizes[16];
        const bool ok = !std::fseek(control, 0x3080, SEEK_SET) && std::fread(sizes, 1, sizeof sizes, control) == sizeof sizes;
        std::fclose(control);
        if (!ok || read64(sizes) > INT64_MAX || read64(sizes + 8) > INT64_MAX) return false;
        result->save = read64(sizes);
        result->journal = read64(sizes + 8);
    } else if (errno != ENOENT) return false;
    return true;
}

extern "C" bool iz_layered_folder(const char* path, IzLayeredMetadata* result) {
    return iz_layered_switch_folder(path, nullptr, result);
}

extern "C" bool iz_layered_incomplete_preparation(const char* path) {
    if (!path || !*path) return false;
    struct stat status{};
    const std::string intent = std::string(path) + "/" IZ_PREPARE_INTENT_NAME;
    return !lstat(intent.c_str(), &status) && !published_preparation(path);
}

extern "C" bool iz_layered_source_nup(const char* folder, uint64_t title, char* out, size_t cap) {
    if (!out || !cap) return false;
    out[0] = 0;
    IzNupWork::Receipt receipt{};
    if (!folder || !*folder || !title || !read_nup_receipt(folder, folder, title, receipt) ||
        !preparation_record_matches(std::string(folder) + "/" IZ_PREPARE_INTENT_NAME) ||
        !preparation_record_matches(std::string(folder) + "/" IZ_PREPARE_READY_NAME)) return false;
    const std::string source(receipt.source);
    if (source.size() >= cap || source.compare(0, 6, "sdmc:/")) return false;
    size_t start = 6;
    for (;;) {
        const size_t end = source.find('/', start);
        const std::string part = source.substr(start, end - start);
        if (part.empty() || part == "." || part == ".." || part.find_first_of("\\:") != std::string::npos ||
            std::any_of(part.begin(), part.end(), [](unsigned char ch) { return ch < 32 || ch == 127; }))
            return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    struct stat st{};
    if (lstat(source.c_str(), &st)) return false;
    std::string first = source;
    if (S_ISDIR(st.st_mode)) {
        const auto slash = source.rfind('/');
        Nup::Found found;
        if (Nup::Entry(source.substr(0, slash), source.substr(slash + 1), true, found) <= 0 ||
            found.parts.empty()) return false;
        first = found.parts.front().path;
        if (first.size() >= cap || lstat(first.c_str(), &st)) return false;
    }
    if (!S_ISREG(st.st_mode) || st.st_size <= 0) return false;
    std::memcpy(out, first.c_str(), first.size() + 1);
    return true;
}

extern "C" bool iz_layered_recoverable_nup(const char* source, const char* destination, uint64_t title) {
    return source && *source && destination && *destination && title &&
        iz_layered_incomplete_preparation(destination) &&
        nup_receipt_matches(destination, source, destination, title);
}

static bool read_nup_selection(const char* source, uint64_t title, Nup::Info& info, Nup::Found* input = nullptr) {
    const std::string path(source);
    const size_t slash = path.find_last_of('/');
    struct stat status{};
    if (slash == std::string::npos || slash + 1 == path.size() || lstat(source, &status) ||
        (!S_ISDIR(status.st_mode) && !S_ISREG(status.st_mode))) return false;
    Nup::Found found;
    std::string error;
    if (Nup::Entry(path.substr(0, slash), path.substr(slash + 1), S_ISDIR(status.st_mode), found) <= 0 ||
        !Nup::Read(found.parts, info, error) || info.title_id != title) return false;
    if (input) *input = std::move(found);
    return true;
}

#include "nup_finish.inc"

// A known mismatch stays blocked during this session if the SD write failed.
extern "C" void iz_layered_remember_nup_damage(const char* folder) {
    std::lock_guard lock{nup_damage_mutex};
    unrecorded_nup_damage.insert(folder);
}

extern "C" bool iz_layered_romfs_blocked(const char* folder) {
    if (!folder || !*folder) return false;
    struct stat status{};
    {
        std::lock_guard lock{nup_damage_mutex};
        if (unrecorded_nup_damage.count(folder)) return true;
    }
    return !lstat((std::string(folder) + "/" IZ_PREPARE_DAMAGED_NAME).c_str(), &status) || errno != ENOENT;
}

extern "C" bool iz_layered_nup_rebuildable(const char* source, const char* folder, uint64_t title) {
    if (!source || !*source || !folder || !*folder || !title) return false;
    struct stat status{};
    IzNupWork::Receipt receipt{};
    const std::string path(folder);
    if (lstat(folder, &status) || !S_ISDIR(status.st_mode) ||
        !read_nup_receipt(path, path, title, receipt) ||
        !preparation_record_matches(path + "/" IZ_PREPARE_INTENT_NAME) ||
        !preparation_record_matches(path + "/" IZ_PREPARE_READY_NAME)) return false;
    Nup::Info info;
    if (!read_nup_selection(source, title, info)) return false;
    const std::string leaf = path.substr(path.find_last_of('/') + 1);
    if (leaf != IzNupWork::version_name(title, info.index_digest) &&
        (leaf != IzNupWork::title_name(title) || std::strcmp(receipt.source, source))) return false;
    IzLayeredMetadata metadata{};
    return iz_layered_romfs_blocked(folder) || !iz_layered_folder(folder, &metadata) ||
        !iz_layered_check_romfs(folder, nullptr, &metadata);
}

extern "C" bool iz_layered_retain_damaged_nup(const char* source, const char* folder, uint64_t title,
                                                char* retained, size_t capacity, char* error, size_t error_size) {
    const auto fail = [&](const char* reason) {
        if (error && error_size) std::snprintf(error, error_size, "%s", reason);
        return false;
    };
    if (!retained || !capacity) return fail("The recovery location is unavailable.");
    retained[0] = 0;
    if (lfs_in_place() || Extract::Look().running || !iz_layered_nup_rebuildable(source, folder, title))
        return fail("The prepared folder could not be confirmed or is in use. Its files were kept.");
    const std::string path(folder);
    const std::string prefix = path.substr(0, path.find_last_of('/')) + "/.brerun-nup-damaged-" + IzNupWork::title_name(title) + "-";
    struct stat retired{};
    for (unsigned i = 1; i <= 1000; ++i) {
        const std::string backup = prefix + std::to_string(i);
        if (backup.size() >= capacity) return fail("The recovery folder path is too long.");
        if (!lstat(backup.c_str(), &retired)) continue;
        if (errno != ENOENT || !nup_no_replace_move(path, backup))
            return fail("Could not move the old prepared copy. Its files were kept.");
        std::memcpy(retained, backup.c_str(), backup.size() + 1);
#ifdef __SWITCH__
        if (R_FAILED(fsdevCommitDevice("sdmc")))
            return fail("The old copy was moved, but the SD write could not be confirmed. Inspect its folder before retrying.");
#endif
        std::lock_guard lock{nup_damage_mutex};
        unrecorded_nup_damage.erase(path);
        return true;
    }
    return fail("All recovery folder names are in use. The old copy was kept.");
}

static bool prepared_nup(const char* source, const char* folder, uint64_t title,
                         IzLayeredMetadata* metadata, Nup::Found* input = nullptr) {
    IzNupWork::Receipt receipt{};
    if (!source || !*source || !folder || !*folder || !title || !metadata ||
        iz_layered_romfs_blocked(folder) || !read_nup_receipt(folder, folder, title, receipt) ||
        !preparation_record_matches(std::string(folder) + "/" IZ_PREPARE_INTENT_NAME) ||
        !iz_layered_folder(folder, metadata) || metadata->title != title ||
        (metadata->kind != 2 && metadata->kind != 3) ||
        !iz_layered_check_romfs(folder, nullptr, metadata)) return false;
    Nup::Info info;
    if (!read_nup_selection(source, title, info, input)) return false;
    const std::string path(folder);
    const std::string leaf = path.substr(path.find_last_of('/') + 1);
    if (leaf == IzNupWork::version_name(title, info.index_digest))
        return info.index_digest == metadata->nup_index;
    if (std::strcmp(source, receipt.source) ||
        !IzNupWork::version_name_matches(path, title, info.index_digest)) return false;
    if (metadata->nup_index[0]) return info.index_digest == metadata->nup_index;
    // Legacy prepared folders recorded the input path and display version.
    for (char& ch : info.display_version) if (ch == '\r' || ch == '\n') ch = ' ';
    return info.display_version.substr(0, sizeof metadata->version - 1) == metadata->version;
}

extern "C" bool iz_layered_prepared_nup(const char* source, const char* folder, uint64_t title,
                                       IzLayeredMetadata* metadata) {
    return prepared_nup(source, folder, title, metadata);
}

extern "C" bool iz_layered_verify_nup_romfs(const char* source, const char* folder, uint64_t title,
                                           char* error, size_t error_size) {
    IzLayeredMetadata metadata{};
    Nup::Found input;
    std::string reason;
    if (!prepared_nup(source, folder, title, &metadata, &input))
        reason = "The original NUP or prepared RomFS changed. Check both files and try again.";
    else if (Extract::StartNupVerify(input.parts, folder, reason)) return true;
    if (error && error_size) std::snprintf(error, error_size, "%s", reason.c_str());
    return false;
}

static bool ready_nup_index(const std::string& path, uint64_t title, const std::string& index) {
    IzNupWork::Receipt receipt{};
    IzLayeredMetadata metadata{};
    return !iz_layered_romfs_blocked(path.c_str()) && read_nup_receipt(path, path, title, receipt) &&
        preparation_record_matches(path + "/" IZ_PREPARE_INTENT_NAME) &&
        iz_layered_folder(path.c_str(), &metadata) && metadata.title == title &&
        (metadata.kind == 2 || metadata.kind == 3) && index == metadata.nup_index &&
        iz_layered_check_romfs(path.c_str(), nullptr, &metadata);
}

static std::string legacy_nup_target(const char* root, uint64_t title) {
    return std::string(root) + "/" + IzNupWork::title_name(title);
}

extern "C" bool iz_layered_nup_copy_ready(const char* root, uint64_t title, const char* index) {
    if (!root || !*root || !title || !index || std::strlen(index) != 64 ||
        std::strspn(index, "0123456789abcdef") != 64) return false;
    return ready_nup_index(std::string(root) + "/" + IzNupWork::version_name(title, index), title, index) ||
        ready_nup_index(legacy_nup_target(root, title), title, index);
}

extern "C" bool iz_layered_verify_nup_duplicate(const char* source, const char* root, uint64_t title, const char* index) {
    if (!source || !iz_layered_nup_copy_ready(root, title, index) || lfs_in_place()) return false;
    const std::string versioned = std::string(root) + "/" + IzNupWork::version_name(title, index);
    const std::string legacy = legacy_nup_target(root, title);
    for (const std::string* folder : {&versioned, &legacy}) {
        IzLayeredMetadata metadata{};
        Nup::Found input;
        if (!prepared_nup(source, folder->c_str(), title, &metadata, &input) ||
            std::strcmp(metadata.nup_index, index)) continue;
        char error[192]{};
        const std::string inventory = *folder + "/" IZ_PREPARE_EXEFS_CONTENT_NAME;
        if (!file_exists(inventory) || !iz_layered_inventory_verify(folder->c_str(), error, sizeof error)) continue;
        std::string reason;
        if (Extract::StartNupVerify(input.parts, *folder, reason)) return true;
    }
    return false;
}

extern "C" bool iz_layered_nup_target(const char* source, const char* root, uint64_t title, char* out, size_t capacity) {
    if (!source || !*source || !root || !*root || !title || !out || !capacity) return false;
    out[0] = 0;
    Nup::Info info;
    if (!read_nup_selection(source, title, info)) return false;
    const std::string versioned = std::string(root) + "/" + IzNupWork::version_name(title, info.index_digest);
    const std::string legacy = legacy_nup_target(root, title);
    const std::string* selected = &versioned;
    struct stat status{};
    IzNupOrphan orphan{};
    if (lstat(versioned.c_str(), &status) && errno == ENOENT &&
        nup_work_orphans(versioned, orphan) && !orphan.present) {
        if ((ready_nup_index(legacy, title, info.index_digest) &&
             nup_receipt_matches(legacy, source, legacy, title)) ||
            iz_layered_recoverable_nup(source, legacy.c_str(), title)) selected = &legacy;
        else if (nup_work_orphans(legacy, orphan) && orphan.present && orphan.verified &&
                nup_receipt_matches(orphan.path, source, legacy, title)) selected = &legacy;
    }
    if (selected->size() >= capacity) return false;
    std::memcpy(out, selected->c_str(), selected->size() + 1);
    return true;
}

extern "C" bool iz_layered_previous_switch(const char* keep, uint64_t keep_title, IzSwitchCopy* result) {
    *result = {};
    Extract::SwitchCopy copy;
    if (lfs_in_place() || !iz_load_library_settings().auto_clean ||
        !Extract::PreviousSwitchCopy(IZ_SWITCH_STAGE_ROOT, keep, keep_title, copy)) return false;
    result->title = copy.title;
    result->bytes = tree_size(IZ_SWITCH_STAGE_ROOT "/" + copy.folder, 6);
    std::snprintf(result->folder, sizeof result->folder, "%s", copy.folder.c_str());
    std::snprintf(result->name, sizeof result->name, "%s", copy.name.c_str());
    return true;
}

extern "C" bool iz_layered_replace_switch(const char* folder, IzStorageProgress progress, void* context) {
    return !lfs_in_place() && Extract::RemoveSwitchCopy(IZ_SWITCH_STAGE_ROOT, folder, progress, context);
}

extern "C" bool iz_layered_switch_pinned(uint64_t title) {
    return title && Extract::SwitchPinned(IZ_SWITCH_STAGE_ROOT, title);
}

extern "C" bool iz_layered_set_switch_pinned(uint64_t title, bool pinned) {
    return Extract::SetSwitchPinned(IZ_SWITCH_STAGE_ROOT, title, pinned);
}

extern "C" bool iz_layered_archive(const char* path) {
    const IzArchiveKind kind = iz_archive_kind(path, nullptr);
    return (kind == IZ_ARCHIVE_NSP || kind == IZ_ARCHIVE_XCI) && iz_archive_first(path);
}

extern "C" int iz_layered_archive_games(const char* path, const char* keys, IzLayeredArchiveEntry* titles, size_t capacity,
                                         char* error, size_t error_size) {
    return iz_layered_stream_games(path, keys, titles, capacity, error, error_size, nullptr);
}

extern "C" int iz_layered_stream_games(const char* path, const char* keys, IzLayeredArchiveEntry* titles, size_t capacity,
                                         char* error, size_t error_size, IzSwitchArchive* stream) {
    std::vector<Extract::Title> choices;
    std::string reason;
    if (!file_exists(keys)) reason = "Put your console's prod.keys beside nx2-brerun.nro or in SD:/switch/.";
    else if (Extract::Games(path, keys, choices, reason, stream)) {
        if (choices.size() > capacity) {
            std::snprintf(error, error_size, "This archive contains too many titles to list.");
            return -1;
        }
        for (size_t index = 0; index < choices.size(); ++index) {
            titles[index].title = choices[index].title;
            titles[index].bytes = choices[index].size;
            titles[index].selects_user = choices[index].selects_user;
            titles[index].arm32 = choices[index].arm32;
            std::snprintf(titles[index].name, sizeof(titles[index].name), "%s", choices[index].name.c_str());
        }
        return static_cast<int>(choices.size());
    }
    std::snprintf(error, error_size, "%s", reason.c_str());
    return -1;
}

extern "C" bool iz_layered_switch_size(const char* path, uint64_t romfs_size, uint64_t* bytes) {
    return Extract::SwitchSize(path, romfs_size, *bytes);
}

extern "C" bool iz_layered_free_space(uint64_t* bytes) {
    return Extract::QueryFreeSpace("sdmc:/", *bytes);
}

extern "C" bool iz_layered_nup_orphan(const char* destination, IzNupOrphan* result) {
    if (!destination || !*destination || !result) return false;
    return nup_work_orphans(destination, *result);
}

extern "C" bool iz_layered_retire_nup_orphan(const char* source, const char* destination, uint64_t title,
                                              char* retained_path, size_t retained_size,
                                              char* error, size_t error_size) {
    auto fail = [&](const char* reason) {
        if (error && error_size) std::snprintf(error, error_size, "%s", reason);
        return false;
    };
    if (error && error_size) *error = 0;
    if (retained_path && retained_size) *retained_path = 0;
    if (!source || !*source || !destination || !*destination || !title || !retained_path || !retained_size)
        return fail("Choose the original NUP, destination and game before moving unfinished work.");
    if (lfs_in_place() || Extract::Look().running)
        return fail("Finish the active game or preparation before moving unfinished work.");
    const std::string into(destination);
    const size_t slash = into.find_last_of('/');
    if (slash == std::string::npos || slash + 1 == into.size())
        return fail("The prepared game destination is incomplete.");
    struct stat status{};
    if (!lstat(destination, &status) || errno != ENOENT)
        return fail("The prepared game destination already exists or could not be checked.");
    IzNupOrphan orphan{};
    if (!nup_work_orphans(into, orphan) || !orphan.present || orphan.count != 1 || !orphan.verified)
        return fail("Exactly one verified unfinished NUP folder is required. Other files were kept.");
    const std::string parent = into.substr(0, slash), work(orphan.path);
    const std::string prefix = IzNupWork::prefix(into);
    if (work.size() <= parent.size() + prefix.size() ||
        work.compare(0, parent.size() + 1, parent + '/') ||
        work.compare(parent.size() + 1, prefix.size(), prefix))
        return fail("The unfinished NUP folder name changed. Its files were kept.");
    const std::string leaf = work.substr(parent.size() + 1);
    if (leaf.find('/') != std::string::npos || leaf.find('\\') != std::string::npos)
        return fail("The unfinished NUP folder path is unsafe.");
    std::string source_name = std::string(source).substr(std::string(source).find_last_of('/') + 1);
    if (source_name.size() > 24) source_name.resize(24);
    for (char& ch : source_name)
        if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '-' && ch != '_' && ch != '.') ch = '_';
    if (source_name.empty()) source_name = "nup";
    char title_name[17];
    std::snprintf(title_name, sizeof title_name, "%016llx", static_cast<unsigned long long>(title));
    const std::string retained = parent + "/.brerun-nup-recovered-" + source_name + "-" + title_name + "-" +
        leaf.substr(sizeof(".unpacking-nup-") - 1);
    if (retained.size() >= retained_size) return fail("The retained NUP folder path is too long to show.");
    if (!lstat(retained.c_str(), &status) || errno != ENOENT)
        return fail("A retained NUP folder already has that name. Nothing was replaced.");
    if (lstat(work.c_str(), &status) || !S_ISDIR(status.st_mode) ||
        !nup_receipt_matches(work, source, into, title))
        return fail("The unfinished NUP folder changed. Its files were kept.");
    // The target does not share the active .unpacking-nup prefix. A failed or
    // interrupted move leaves either the original or the retained copy to inspect.
    if (!nup_no_replace_move(work, retained))
        return fail("Could not move the unfinished NUP folder without replacement. Files were kept.");
    std::snprintf(retained_path, retained_size, "%s", retained.c_str());
#ifdef __SWITCH__
    if (R_FAILED(fsdevCommitDevice("sdmc")))
        return fail("The retained NUP folder was moved, but the SD commit failed. Inspect its path.");
#endif
    if (lstat(retained.c_str(), &status) || !S_ISDIR(status.st_mode) ||
        !nup_receipt_matches(retained, source, into, title))
        return fail("The retained NUP folder changed after moving. Inspect its path.");
    return true;
}

extern "C" bool iz_layered_retire_published_nup(const char* source, const char* destination, uint64_t title,
                                                 char* retained_path, size_t retained_size,
                                                 char* error, size_t error_size) {
    auto fail = [&](const char* reason) {
        if (error && error_size) std::snprintf(error, error_size, "%s", reason);
        return false;
    };
    if (error && error_size) *error = 0;
    if (retained_path && retained_size) *retained_path = 0;
    if (!source || !*source || !destination || !*destination || !title || !retained_path || !retained_size)
        return fail("Choose the original NUP and its interrupted prepared folder.");
    if (!managed_nup_target(source, destination, title))
        return fail("The selected folder is not this game's BreRun preparation.");
    if (lfs_in_place() || Extract::Look().running)
        return fail("Finish the active game or preparation before moving files.");
    struct stat status{};
    if (lstat(destination, &status) || !S_ISDIR(status.st_mode) ||
        !iz_layered_incomplete_preparation(destination) ||
        !nup_receipt_matches(destination, source, destination, title))
        return fail("The interrupted NUP folder changed. Its files were kept.");
    const std::string parent = std::string(destination).substr(0, std::string(destination).find_last_of('/'));
    char title_name[17];
    std::snprintf(title_name, sizeof title_name, "%016llx", static_cast<unsigned long long>(title));
    std::string retained;
    for (unsigned number = 1; number <= 99; ++number) {
        retained = parent + "/.brerun-nup-incomplete-" + title_name + "-" + std::to_string(number);
        if (lstat(retained.c_str(), &status)) {
            if (errno == ENOENT) break;
            return fail("Could not check the retained folder name. Files were kept.");
        }
        retained.clear();
    }
    if (retained.empty() || retained.size() >= retained_size)
        return fail("No safe name is available for preserving the interrupted NUP folder.");
#ifdef __SWITCH__
    if (R_FAILED(fsdevCommitDevice("sdmc")))
        return fail("Could not confirm the interrupted files on the SD card. They were kept.");
#endif
    if (!nup_no_replace_move(destination, retained))
        return fail("Could not preserve the interrupted folder without replacement. Files were kept.");
    std::snprintf(retained_path, retained_size, "%s", retained.c_str());
#ifdef __SWITCH__
    if (R_FAILED(fsdevCommitDevice("sdmc")))
        return fail("The interrupted folder was moved, but the SD commit failed. Inspect its path.");
#endif
    if (!lstat(destination, &status) || errno != ENOENT ||
        lstat(retained.c_str(), &status) || !S_ISDIR(status.st_mode) ||
        !nup_receipt_matches(retained, source, destination, title))
        return fail("The preserved folder changed after moving. Inspect its path.");
    return true;
}

extern "C" bool iz_layered_plan_nup(const char* source, const char* destination, uint64_t title,
                                     uint64_t* bytes, char* error, size_t error_size) {
    return iz_layered_check_nup(source, destination, title, bytes, nullptr, nullptr, error, error_size);
}

extern "C" bool iz_layered_check_nup(const char* source, const char* destination, uint64_t title,
                                     uint64_t* bytes, IzNupCancel cancelled, void* context,
                                     char* error, size_t error_size) {
    if (error && error_size) *error = 0;
    std::vector<Nup::Part> parts;
    std::string reason;
    uint64_t needed = 0;
    const bool ready = nup_preflight(source, destination, title, parts, needed, reason, cancelled, context);
    if (bytes) *bytes = ready ? needed : 0;
    if (!ready && error && error_size) std::snprintf(error, error_size, "%s", reason.c_str());
    return ready;
}

extern "C" bool iz_layered_unpack_nup(const char* source, const char* destination, uint64_t title,
                                       char* error, size_t error_size) {
    return iz_layered_start_checked_nup(source, destination, title, 0, nullptr, nullptr, error, error_size);
}

extern "C" bool iz_layered_start_checked_nup(const char* source, const char* destination, uint64_t title,
                                             uint64_t bytes, IzNupCancel cancelled, void* context,
                                             char* error, size_t error_size) {
    if (error && error_size) *error = 0;
    std::vector<Nup::Part> parts;
    std::string reason;
    bool started = nup_preflight(source, destination, title, parts, bytes, reason, cancelled, context);
    if (started && cancelled && cancelled(context)) {
        reason = "NUP check cancelled.";
        started = false;
    }
    if (started) started = Extract::StartNup(parts, source, destination, title, reason);
    if (!started && error && error_size) std::snprintf(error, error_size, "%s", reason.c_str());
    return started;
}

extern "C" bool iz_layered_usb_archive_ready(const char* source, const char* destination, uint64_t game_title) {
    if (!source || !destination || !game_title ||
        !preparation_record_matches(std::string(destination) + "/" IZ_PREPARE_READY_NAME)) return false;
    IzArchiveWork::Receipt recorded{}, expected{};
    if (!IzArchiveWork::read_receipt(destination, recorded) || (recorded.title & ~0xfffull) != game_title) return false;
    char adjacent[IZ_ARCHIVE_PATH_CAP];
    const int update = iz_archive_find_update(source, adjacent);
    if (update < 0) return false;
    using Archive = std::unique_ptr<IzSwitchArchive, decltype(&iz_archive_destroy)>;
    Archive base{iz_archive_create(source), iz_archive_destroy};
    Archive patch{update ? iz_archive_create(adjacent) : nullptr, iz_archive_destroy};
    return IzArchiveWork::make(destination, source, update ? adjacent : "", recorded.title,
                              base.get(), patch.get(), expected) &&
           !std::memcmp(&recorded, &expected, sizeof recorded);
}

static bool start_archive(const char* path, const char* destination, const char* keys, uint64_t title,
                          const char* confirmed, char* error, size_t error_size) {
    std::string reason;
    bool started = false;
    if (!file_exists(keys)) {
        reason = "Put your console's prod.keys beside nx2-brerun.nro or in SD:/switch/.";
    } else {
        char adjacent[IZ_ARCHIVE_PATH_CAP];
        const int update = iz_archive_find_update(path, adjacent);
        bool enabled = true;
        if (update < 0 || (!update && !iz_archive_updates_enabled(path, &enabled)))
            reason = "Could not locate the update. Check the update setting and archive parts.";
        else {
            std::string patch;
            if (update) patch = adjacent;
            else if (enabled) patch = title_update(path, title);
            started = Extract::StartNsp(path, patch, keys, destination, title, reason, confirmed);
        }
    }
    if (!started) std::snprintf(error, error_size, "%s", reason.c_str());
    return started;
}

extern "C" bool iz_layered_unpack(const char* path, const char* destination, const char* keys, uint64_t title,
                                   char* error, size_t error_size) {
    return start_archive(path, destination, keys, title, "", error, error_size);
}

extern "C" bool iz_layered_copy_usb_romfs(const char* source, const char* destination, const IzLayeredMetadata* metadata,
                                         char* error, size_t error_size) {
    std::string reason;
    if (Extract::StartUsbRomfs(source, destination, *metadata, reason)) return true;
    std::snprintf(error, error_size, "%s", reason.c_str());
    return false;
}

extern "C" bool iz_layered_recover_archive(const char* path, const char* destination, const char* keys, uint64_t title,
                                            const char* confirmed, char* error, size_t error_size) {
    if (!confirmed || !*confirmed || lfs_in_place()) {
        std::snprintf(error, error_size, "Finish the active game and select the unfinished archive folder again.");
        return false;
    }
    return start_archive(path, destination, keys, title, confirmed, error, error_size);
}

extern "C" bool iz_layered_stage_switch(const char* imported, const char* destination, uint64_t title, uint64_t romfs_size,
                                        const char* name, const char* replace, uint64_t reclaim, uint64_t fresh, char* error, size_t error_size) {
    std::string reason;
    if (Extract::StartSwitch(imported, destination, title, romfs_size, name, replace, reclaim, reason, {}, fresh))
        return true;
    std::snprintf(error, error_size, "%s", reason.c_str());
    return false;
}

extern "C" bool iz_layered_recover_switch(const char* imported, const char* destination, uint64_t title, uint64_t romfs_size,
                                          const char* name, const char* replace, uint64_t reclaim, const char* confirmed,
                                          char* error, size_t error_size) {
    if (!confirmed || !*confirmed || lfs_in_place()) {
        std::snprintf(error, error_size, "Finish the active game and select the unfinished Switch 1 folder again.");
        return false;
    }
    std::string reason;
    if (Extract::StartSwitch(imported, destination, title, romfs_size, name, replace, reclaim, reason, confirmed))
        return true;
    std::snprintf(error, error_size, "%s", reason.c_str());
    return false;
}

extern "C" void iz_layered_poll(IzLayeredProgress* result) {
    const Extract::Progress progress = Extract::Look();
    result->running = progress.running;
    result->finished = progress.finished;
    result->cancelled = progress.cancelled;
    result->romfs_mismatch = progress.romfs_mismatch;
    result->done = progress.done;
    result->total = progress.total;
    std::snprintf(result->stage, sizeof(result->stage), "%s", progress.stage.c_str());
    std::snprintf(result->error, sizeof(result->error), "%s", progress.error.c_str());
    std::snprintf(result->recovery, sizeof(result->recovery), "%s", progress.recovery.c_str());
}

extern "C" void iz_layered_cancel(void) { Extract::Cancel(); }
extern "C" void iz_layered_clear(void) { Extract::Clear(); }
extern "C" void iz_layered_stop(void) { Extract::Stop(); }

static bool settings_valid(const IzLayeredSettings& s) {
    return s.method <= IZ_LAYERED_ENABLED && s.mode <= IZ_DONOR_TITLE &&
           s.slot >= 1 && s.slot <= 9 && s.self_slot <= 9 && s.gpu_mib <= UINT32_MAX >> 20 &&
           (s.standin == IZ_STANDIN_AUTO || s.standin == IZ_STANDIN_ON || s.standin == IZ_STANDIN_OFF);
}

// Reject incomplete or ambiguous save routes. Unknown optional fields are left
// to their owning versions. An invalid optional GPU setting still means Auto.
static bool parse_layered_config(FILE* file, IzLayeredSettings& s) {
    struct stat status{};
    if (fstat(fileno(file), &status) || !S_ISREG(status.st_mode) || status.st_size <= 0 ||
        status.st_size > 65536) return false;
    static const char* const required[] = {"method=", "mode=", "donor=", "slot=", "self_slot=",
                                            "whole=", "ask=", "self=", "ngc="};
    constexpr unsigned fields = sizeof required / sizeof *required;
    unsigned row = 0;
    bool saves_seen = false, overlay32_seen = false, standin_seen = false, pin_seen = false, slot_seen = false;
    size_t bytes = 0;
    for (;;) {
        char line[256];
        size_t used = 0;
        int ch;
        while ((ch = std::fgetc(file)) != EOF) {
            if (++bytes > static_cast<size_t>(status.st_size) || !ch) return false;
            if (ch == '\n') break;
            if (used < sizeof line - 1) line[used] = static_cast<char>(ch);
            ++used;
        }
        if (ch == EOF && !used) break;
        if (used >= sizeof line) {
            if (row < fields) return false;
            line[sizeof line - 1] = 0;
        } else {
            if (used && line[used-1] == '\r') --used;
            line[used] = 0;
        }
        const char* end = line + std::strlen(line);
        auto number = [end](const char* start, auto& value, int base = 10) {
            const auto result = std::from_chars(start, end, value, base);
            return result.ec == std::errc{} && result.ptr == end;
        };
        if (row < fields) {
            const size_t n = std::strlen(required[row]);
            if (std::strncmp(line, required[row], n)) return false;
            const char *v = line + n;
            if (row == 2) {
                if (end - v > 16 || !number(v, s.donor, 16)) return false;
            } else {
                unsigned value;
                if (!number(v, value) || (row >= 5 && value > 1)) return false;
                switch (row) {
                    case 0: s.method = value; break;
                    case 1: s.mode = value; break;
                    case 3: s.slot = value; break;
                    case 4: s.self_slot = value; break;
                    case 5: s.whole = value; break;
                    case 6: s.ask = value; break;
                    case 7: s.self = value; break;
                    case 8: s.ngc = value; break;
                }
            }
            ++row;
        } else if (!std::strncmp(line, "sdsaves=", 8)) {
            if (saves_seen || (std::strcmp(line + 8, "0") && std::strcmp(line + 8, "1"))) return false;
            saves_seen = true;
            s.sdsaves = line[8] == '1';
        } else if (!std::strncmp(line, "overlay32=", 10)) {
            if (overlay32_seen || (std::strcmp(line + 10, "0") && std::strcmp(line + 10, "1"))) return false;
            overlay32_seen = true;
            s.overlay32 = line[10] == '1';
        } else if (!std::strncmp(line, "standin=", 8)) {
            if (standin_seen) return false;
            standin_seen = true;
            if (!std::strcmp(line + 8, "on")) s.standin = IZ_STANDIN_ON;
            else if (!std::strcmp(line + 8, "off")) s.standin = IZ_STANDIN_OFF;
            else if (std::strcmp(line + 8, "auto")) return false;
        } else if (!std::strncmp(line, "slot_selected=", 14)) {
            if (slot_seen || (std::strcmp(line + 14, "0") && std::strcmp(line + 14, "1"))) return false;
            slot_seen = true;
            s.slot_selected = line[14] == '1';
        } else if (!std::strncmp(line, "pinned_donor=", 13)) {
            if (pin_seen || (std::strcmp(line + 13, "0") && std::strcmp(line + 13, "1"))) return false;
            pin_seen = true;
            s.pinned_donor = line[13] == '1';
            if (s.pinned_donor && (s.mode != IZ_DONOR_TITLE || !s.donor)) return false;
        } else if (!std::strncmp(line, "gpu_mib=", 8)) {
            unsigned value;
            if (used < sizeof line && number(line + 8, value) && value <= UINT32_MAX >> 20) s.gpu_mib = value;
        } else {
            for (const auto* key : required)
                if (!std::strncmp(line, key, std::strlen(key))) return false;
        }
    }
    return row == fields && !std::ferror(file) && bytes == static_cast<size_t>(status.st_size) && settings_valid(s);
}

extern "C" IzLayeredConfigStatus iz_layered_settings_load(const char* directory, IzLayeredSettings* out) {
    *out = {.slot = 1, .whole = true, .ask = true, .self = true, .ngc = true, .sdsaves = true};
    if (!*directory) return IZ_CONFIG_MISSING;
    const std::string path = std::string(directory) + "/layered.cfg";
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file && errno == ENOENT) file = std::fopen((path + ".previous").c_str(), "rb");
    if (!file) return errno == ENOENT ? IZ_CONFIG_MISSING : IZ_CONFIG_ERROR;
    IzLayeredSettings parsed = *out;
    const bool ok = parse_layered_config(file, parsed);
    if (std::fclose(file) || !ok) return IZ_CONFIG_ERROR;
    *out = parsed;
    return IZ_CONFIG_READY;
}

extern "C" bool iz_layered_settings_read(const char* directory, IzLayeredSettings* out) {
    return iz_layered_settings_load(directory, out) == IZ_CONFIG_READY;
}

extern "C" bool iz_layered_settings_write(const char* directory, const IzLayeredSettings* s) {
    if (!settings_valid(*s)) return false;
    if (mkdir(directory, 0777) && errno != EEXIST) return false;
    const std::string path = std::string(directory) + "/layered.cfg";
    const std::string pending = path + ".tmp";
    const std::string previous = path + ".previous";
    struct stat st{};
    const bool active = !stat(path.c_str(), &st);
    if (active ? !S_ISREG(st.st_mode) : errno != ENOENT) return false;
    FILE* file = std::fopen(pending.c_str(), "w");
    if (!file) return false;
    const int printed = std::fprintf(file, "method=%u\nmode=%u\ndonor=%016llx\nslot=%u\nself_slot=%u\nwhole=%u\nask=%u\nself=%u\nngc=%u\nsdsaves=%u\n",
        s->method, s->mode, static_cast<unsigned long long>(s->donor), s->slot, s->self_slot,
        unsigned(s->whole), unsigned(s->ask), unsigned(s->self), unsigned(s->ngc), unsigned(s->sdsaves));
    bool ok = printed > 0;
    if (ok && s->slot_selected) ok = std::fprintf(file, "slot_selected=1\n") > 0;
    if (ok && s->pinned_donor && s->mode == IZ_DONOR_TITLE && s->donor)
        ok = std::fprintf(file, "pinned_donor=1\n") > 0;
    if (ok && s->gpu_mib) ok = std::fprintf(file, "gpu_mib=%u\n", s->gpu_mib) > 0;
    if (ok && s->overlay32) ok = std::fprintf(file, "overlay32=1\n") > 0;
    if (ok && s->standin != IZ_STANDIN_AUTO)
        ok = std::fprintf(file, "standin=%s\n", s->standin == IZ_STANDIN_ON ? "on" : "off") > 0;
    ok = ok && !std::fflush(file) && !fsync(fileno(file));
    if (std::fclose(file)) ok = false;
    /* Horizon cannot rename a file over an existing destination. */
    if (ok && active)
        ok = (!unlink(previous.c_str()) || errno == ENOENT) && !std::rename(path.c_str(), previous.c_str());
    if (!ok) {
        unlink(pending.c_str());
        return false;
    }
    if (std::rename(pending.c_str(), path.c_str())) {
        if (active) std::rename(previous.c_str(), path.c_str());
        unlink(pending.c_str());
        return false;
    }
    unlink(previous.c_str());
    return true;
}

extern "C" uint64_t iz_layered_slot_size(const char* path) {
    DIR* dir = opendir(path);
    if (!dir) return 0;
    uint64_t largest = 0;
    while (dirent* row = readdir(dir)) {
        if (std::strlen(row->d_name) != 32) continue;
        largest = std::max(largest, tree_size(std::string(path) + '/' + row->d_name, 20));
    }
    closedir(dir);
    return largest;
}
