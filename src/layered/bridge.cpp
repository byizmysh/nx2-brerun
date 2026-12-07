#include "bridge.h"
#include "direct_metadata.h"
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
bool nup_receipt_matches(const std::string& work, const std::string& source,
                         const std::string& into, uint64_t title) {
    const std::string marker = work + '/' + IzNupWork::receipt_name;
    const int fd = open(marker.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st{};
    IzNupWork::Receipt receipt{};
    const bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size == sizeof receipt &&
        read(fd, &receipt, sizeof receipt) == sizeof receipt &&
        IzNupWork::valid(receipt, into) && source == receipt.source && title == receipt.title;
    close(fd);
    return ok;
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
                   std::vector<Nup::Part>& parts, uint64_t& needed, std::string& error) {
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
    Nup::Found found;
    const int count = Nup::Entry(from.substr(0, source_slash), from.substr(source_slash + 1), folder, found);
    if (count < 1 || found.parts.size() != static_cast<size_t>(count)) {
        error = "The NUP is incomplete or its first part could not be found.";
        return false;
    }
    for (const Nup::Part& part : found.parts) {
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
    if (!Extract::NupSize(found.parts, needed, error) || !needed) {
        if (error.empty()) error = "Could not calculate the prepared game's size.";
        return false;
    }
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
    if (!read_image(path, &image) || !image.romfs_parts) return false;
    unsigned char header[80];
    size_t read = 0;
    for (unsigned i = 0; read < sizeof header && i < image.romfs_parts; ++i) {
        char leaf[16];
        std::snprintf(leaf, sizeof leaf, "/%02u", i);
        FILE* file = std::fopen((std::string(path) + leaf).c_str(), "rb");
        if (!file) return false;
        const size_t n = std::fread(header + read, 1, sizeof header - read, file);
        const bool ok = n && !std::ferror(file);
        if (std::fclose(file) || !ok) return false;
        read += n;
    }
    if (read != sizeof header || !romfs_image_fits(header, image.bytes)) return false;
    *size = image.bytes;
    return true;
}

extern "C" bool iz_layered_switch_folder(const char* path, const char* romfs_source, IzLayeredMetadata* result) {
    const std::string root(path);
    if (!published_preparation(root)) return false;
    const std::string local_image = root + "/romfs.bin";
    const std::string image = romfs_source ? romfs_source : local_image;
    if (!file_exists(root + "/exefs/main") && !file_exists(root + "/exefs.nsp")) return false;
    *result = {};
    result->aspace = -1;
    if (!read_image(image, result) || (!result->bytes && !directory_exists(root + "/romfs"))) return false;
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
            if (!std::strcmp(line, "title_id")) result->title = std::strtoull(value, nullptr, 16);
            else if (!std::strcmp(line, "kind")) result->kind = std::atoi(value);
            else if (!std::strcmp(line, "aspace")) result->aspace = std::atoi(value);
            else if (!std::strcmp(line, "save")) result->save = std::strtoull(value, nullptr, 10);
            else if (!std::strcmp(line, "journal")) result->journal = std::strtoull(value, nullptr, 10);
            else if (!std::strcmp(line, "title")) std::snprintf(result->name, sizeof(result->name), "%s", value);
            else if (!std::strcmp(line, "version")) std::snprintf(result->version, sizeof(result->version), "%s", value);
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
        std::fclose(info);
    }
    if (invalid_expected_image || (has_expected_image && expected_image != result->bytes)) return false;
    if (borrowed != (romfs_source != nullptr)) return false;
    if (borrowed) {
        struct stat st;
        if (!result->bytes || !lstat(local_image.c_str(), &st) || errno != ENOENT) return false;
    }
    int direct_flags = -1;
    if (!result->title) {
        if (FILE* info = std::fopen((root + "/direct.txt").c_str(), "r")) {
            unsigned long long id = 0;
            char line[512];
            if (std::fgets(line, sizeof(line), info) &&
                std::sscanf(line, "%llx %d %127[^\r\n]", &id, &result->kind, result->name) >= 2)
                result->title = id;
            IzDirectRequirements requirements;
            iz_read_direct_requirements(info, &requirements);
            if (!std::ferror(info)) {
                result->save = requirements.save_bytes;
                result->journal = requirements.journal_bytes;
                direct_flags = requirements.flags;
                result->aspace = requirements.aspace;
            }
            std::fclose(info);
        }
    }
    if (FILE* npdm = std::fopen((root + "/exefs/main.npdm").c_str(), "rb")) {
        uint8_t meta[0x80], aci[0x18];
        if (std::fread(meta, 1, sizeof(meta), npdm) == sizeof(meta) && !std::memcmp(meta, "META", 4)) {
            if (!(meta[0x0c] & 1)) {
                result->kind = 4;
                result->aspace = (meta[0x0c] >> 1) & 7;
            }
            if (!result->title && !std::fseek(npdm, read32(meta + 0x70), SEEK_SET) &&
                std::fread(aci, 1, sizeof(aci), npdm) == sizeof(aci) && !std::memcmp(aci, "ACI0", 4))
                result->title = read64(aci + 0x10);
        }
        std::fclose(npdm);
    } else if (errno == ENOENT && direct_flags >= 0 && !(direct_flags & 1)) {
        result->kind = 4;
    }
    result->title &= ~0xfffull;
    if (result->kind < 1 || result->kind > 4)
        result->kind = (result->title >> 56) == 4 ? 2 : 1;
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

extern "C" bool iz_layered_recoverable_nup(const char* source, const char* destination, uint64_t title) {
    return source && *source && destination && *destination && title &&
        iz_layered_incomplete_preparation(destination) &&
        nup_receipt_matches(destination, source, destination, title);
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
    std::vector<Extract::Title> choices;
    std::string reason;
    if (!file_exists(keys)) reason = "Put your console's prod.keys beside nx2-brerun.nro or in SD:/switch/.";
    else if (Extract::Games(path, keys, choices, reason)) {
        if (choices.size() > capacity) {
            std::snprintf(error, error_size, "This archive contains too many titles to list.");
            return -1;
        }
        for (size_t index = 0; index < choices.size(); ++index) {
            titles[index].title = choices[index].title;
            titles[index].bytes = choices[index].size;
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
    char expected[256];
    std::snprintf(expected, sizeof expected, IZ_SHARED_DATA "/games/%016llx",
                  static_cast<unsigned long long>(title & ~UINT64_C(0xfff)));
    if (std::strcmp(destination, expected))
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
    if (error && error_size) *error = 0;
    std::vector<Nup::Part> parts;
    std::string reason;
    uint64_t needed = 0;
    const bool ready = nup_preflight(source, destination, title, parts, needed, reason);
    if (bytes) *bytes = ready ? needed : 0;
    if (!ready && error && error_size) std::snprintf(error, error_size, "%s", reason.c_str());
    return ready;
}

extern "C" bool iz_layered_unpack_nup(const char* source, const char* destination, uint64_t title,
                                       char* error, size_t error_size) {
    if (error && error_size) *error = 0;
    std::vector<Nup::Part> parts;
    std::string reason;
    uint64_t needed = 0;
    bool started = nup_preflight(source, destination, title, parts, needed, reason);
    if (started) started = Extract::StartNup(parts, source, destination, title, reason);
    if (!started && error && error_size) std::snprintf(error, error_size, "%s", reason.c_str());
    return started;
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
        if (update < 0) reason = "Could not locate the adjacent update. Check that its first part is present.";
        else started = Extract::StartNsp(path, update ? adjacent : title_update(path, title), keys, destination, title,
                                         reason, confirmed);
    }
    if (!started) std::snprintf(error, error_size, "%s", reason.c_str());
    return started;
}

extern "C" bool iz_layered_unpack(const char* path, const char* destination, const char* keys, uint64_t title,
                                   char* error, size_t error_size) {
    return start_archive(path, destination, keys, title, "", error, error_size);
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
                                        const char* name, const char* replace, uint64_t reclaim, char* error, size_t error_size) {
    std::string reason;
    if (Extract::StartSwitch(imported, destination, title, romfs_size, name, replace, reclaim, reason))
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
    result->done = progress.done;
    result->total = progress.total;
    std::snprintf(result->stage, sizeof(result->stage), "%s", progress.stage.c_str());
    std::snprintf(result->error, sizeof(result->error), "%s", progress.error.c_str());
    std::snprintf(result->recovery, sizeof(result->recovery), "%s", progress.recovery.c_str());
}

extern "C" void iz_layered_cancel(void) { Extract::Cancel(); }
extern "C" void iz_layered_clear(void) { Extract::Clear(); }
extern "C" void iz_layered_stop(void) { Extract::Stop(); }

extern "C" bool iz_layered_settings_read(const char* directory, IzLayeredSettings* out) {
    *out = {.slot = 1, .whole = true, .ask = true, .self = true, .ngc = true, .sdsaves = true};
    if (!*directory) return false;
    const std::string path = std::string(directory) + "/layered.cfg";
    FILE* file = std::fopen(path.c_str(), "r");
    if (!file && errno == ENOENT) file = std::fopen((path + ".previous").c_str(), "r");
    if (!file) return false;
    unsigned whole, ask, self, ngc;
    unsigned long long donor;
    const bool ok = std::fscanf(file, "method=%u\nmode=%u\ndonor=%llx\nslot=%u\nself_slot=%u\nwhole=%u\nask=%u\nself=%u\nngc=%u",
                    &out->method, &out->mode, &donor, &out->slot, &out->self_slot, &whole, &ask, &self, &ngc) == 9 &&
        out->method <= IZ_LAYERED_ENABLED && out->mode <= IZ_DONOR_TITLE &&
        out->slot >= 1 && out->slot <= 9 && out->self_slot <= 9;
    if (ok) {
        out->donor = donor;
        out->whole = whole != 0;
        out->ask = ask != 0;
        out->self = self != 0;
        out->ngc = ngc != 0;
        char line[64];
        while (std::fgets(line, sizeof line, file)) {
            if (!std::strchr(line, '\n') && !std::feof(file)) {
                int ch;
                while ((ch = std::fgetc(file)) != '\n' && ch != EOF) {}
                continue;
            }
            line[std::strcspn(line, "\r\n")] = 0;
            if (!std::strncmp(line, "gpu_mib=", 8)) {
                unsigned value = 0;
                const char *end = line + std::strlen(line);
                const auto parsed = std::from_chars(line + 8, end, value);
                if (parsed.ec == std::errc{} && parsed.ptr == end && value <= UINT32_MAX >> 20)
                    out->gpu_mib = value;
            }
            else if (!std::strcmp(line, "sdsaves=0")) out->sdsaves = false;
            else if (!std::strcmp(line, "sdsaves=1")) out->sdsaves = true;
            else if (!std::strcmp(line, "standin=on")) out->standin = IZ_STANDIN_ON;
            else if (!std::strcmp(line, "standin=off")) out->standin = IZ_STANDIN_OFF;
        }
    } else {
        *out = {.slot = 1, .whole = true, .ask = true, .self = true, .ngc = true, .sdsaves = true};
    }
    std::fclose(file);
    return ok;
}

extern "C" bool iz_layered_settings_write(const char* directory, const IzLayeredSettings* s) {
    if (s->gpu_mib > UINT32_MAX >> 20) return false;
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
    if (ok && s->gpu_mib) ok = std::fprintf(file, "gpu_mib=%u\n", s->gpu_mib) > 0;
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
