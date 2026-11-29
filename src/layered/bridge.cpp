#include "bridge.h"
#include "upstream/extract.h"

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

namespace {

bool file_exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool directory_exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

uint32_t read32(const uint8_t* bytes) {
    return bytes[0] | uint32_t(bytes[1]) << 8 | uint32_t(bytes[2]) << 16 | uint32_t(bytes[3]) << 24;
}

uint64_t read64(const uint8_t* bytes) {
    return read32(bytes) | uint64_t(read32(bytes + 4)) << 32;
}

bool nup_parts(const std::string& path, std::vector<Nup::Part>& parts) {
    auto slash = path.rfind('/');
    if (slash == std::string::npos) return false;
    Nup::Found found;
    const int count = Nup::Entry(path.substr(0, slash), path.substr(slash + 1),
                                directory_exists(path), found);
    if (count > 0) parts = std::move(found.parts);
    else if (file_exists(path)) {
        struct stat st{};
        if (!stat(path.c_str(), &st) && st.st_size > 0)
            parts.push_back({path, static_cast<uint64_t>(st.st_size)});
    }
    return !parts.empty();
}

std::string title_update(const std::string& path, uint64_t title) {
    if (!title || path.size() < 4 || strcasecmp(path.c_str() + path.size() - 4, ".nsp")) return {};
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
        if (name.size() < 4 || strcasecmp(name.c_str() + name.size() - 4, ".nsp") ||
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

}

extern "C" bool iz_layered_folder(const char* path, IzLayeredMetadata* result) {
    const std::string root(path);
    const std::string image = root + "/romfs.bin";
    if (!file_exists(root + "/exefs/main") && !file_exists(root + "/exefs.nsp")) return false;
    if (!file_exists(image) && !directory_exists(root + "/romfs")) return false;
    *result = {};
    result->aspace = -1;
    struct stat st;
    if (!stat(image.c_str(), &st) && st.st_size > 0) result->bytes = st.st_size;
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
        }
        std::fclose(info);
    }
    if (!result->title) {
        if (FILE* info = std::fopen((root + "/direct.txt").c_str(), "r")) {
            unsigned long long id = 0, save = 0, journal = 0;
            char line[512];
            if (std::fgets(line, sizeof(line), info) &&
                std::sscanf(line, "%llx %d %127[^\r\n]", &id, &result->kind, result->name) >= 2)
                result->title = id;
            if (std::fgets(line, sizeof(line), info) && std::sscanf(line, "save %llu %llu", &save, &journal) == 2) {
                result->save = save;
                result->journal = journal;
            }
            if (std::fgets(line, sizeof(line), info)) std::sscanf(line, "aspace %d", &result->aspace);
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
    }
    result->title &= ~0xfffull;
    if (result->kind < 1 || result->kind > 4)
        result->kind = (result->title >> 56) == 4 ? 2 : 1;
    return true;
}

extern "C" bool iz_layered_archive(const char* path) {
    const size_t n = std::strlen(path);
    return n >= 4 && (!strcasecmp(path + n - 4, ".nsp") || !strcasecmp(path + n - 4, ".xci"));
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

extern "C" bool iz_layered_can_unpack(const char* path, bool nup, uint64_t* bytes, char* error, size_t error_size) {
    *bytes = 0;
    if (!nup) return true;
    std::vector<Nup::Part> parts;
    std::string reason = "Could not read the NUP parts.";
    if (nup_parts(path, parts) && Extract::NupSize(parts, *bytes, reason)) {
        const uint64_t space = Extract::FreeSpace("sdmc:/");
        if (!space || space >= *bytes) return true;
        reason = "There is not enough space to keep both the NUP and the extracted game.";
    }
    std::snprintf(error, error_size, "%s", reason.c_str());
    return false;
}

extern "C" bool iz_layered_unpack(const char* path, const char* destination, const char* keys, bool nup, uint64_t title,
                                   char* error, size_t error_size) {
    std::string reason;
    bool started = false;
    if (nup) {
        std::vector<Nup::Part> parts;
        if (nup_parts(path, parts)) started = Extract::StartNup(parts, destination, reason);
        else reason = "Could not read the NUP parts.";
    } else if (!file_exists(keys)) {
        reason = "Put your console's prod.keys beside nx2-brerun.nro or in SD:/switch/.";
    } else {
        started = Extract::StartNsp(path, title_update(path, title), keys, destination, title, reason);
    }
    if (!started) std::snprintf(error, error_size, "%s", reason.c_str());
    return started;
}

extern "C" void iz_layered_poll(IzLayeredProgress* result) {
    const Extract::Progress progress = Extract::Look();
    result->running = progress.running;
    result->finished = progress.finished;
    result->done = progress.done;
    result->total = progress.total;
    std::snprintf(result->stage, sizeof(result->stage), "%s", progress.stage.c_str());
    std::snprintf(result->error, sizeof(result->error), "%s", progress.error.c_str());
}

extern "C" void iz_layered_cancel(void) { Extract::Cancel(); }
extern "C" void iz_layered_clear(void) { Extract::Clear(); }
extern "C" void iz_layered_stop(void) { Extract::Stop(); }

extern "C" bool iz_layered_settings_read(const char* directory, IzLayeredSettings* out) {
    *out = {.slot = 1, .whole = true, .ask = true, .self = true, .ngc = true};
    if (!*directory) return false;
    FILE* file = std::fopen((std::string(directory) + "/layered.cfg").c_str(), "r");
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
    } else {
        *out = {.slot = 1, .whole = true, .ask = true, .self = true, .ngc = true};
    }
    std::fclose(file);
    return ok;
}

extern "C" bool iz_layered_settings_write(const char* directory, const IzLayeredSettings* s) {
    if (mkdir(directory, 0777) && errno != EEXIST) return false;
    const std::string path = std::string(directory) + "/layered.cfg";
    const std::string pending = path + ".tmp";
    FILE* file = std::fopen(pending.c_str(), "w");
    if (!file) return false;
    const int printed = std::fprintf(file, "method=%u\nmode=%u\ndonor=%016llx\nslot=%u\nself_slot=%u\nwhole=%u\nask=%u\nself=%u\nngc=%u\n",
        s->method, s->mode, static_cast<unsigned long long>(s->donor), s->slot, s->self_slot,
        unsigned(s->whole), unsigned(s->ask), unsigned(s->self), unsigned(s->ngc));
    const int closed = std::fclose(file);
    if (printed > 0 && !closed && !std::rename(pending.c_str(), path.c_str())) return true;
    std::remove(pending.c_str());
    return false;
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
