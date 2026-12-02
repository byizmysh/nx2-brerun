// SPDX-License-Identifier: GPL-2.0-or-later
#include "modsets.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <map>
#include <new>
#include <string>
#include <sys/stat.h>
#include <vector>

struct FileRow { std::string path, status; };
struct IzModFiles {
    std::string data, selection;
    std::vector<std::string> enabled;
    int slot = 0;
    std::vector<FileRow> rows;
    std::string note, about;
    char profile[65]{};
};

namespace {
struct Occupants { int last = -1; unsigned files = 0; bool dir = false; };
struct Scan {
    IzModReadContinue keep_reading;
    void *context;
    std::map<std::string, Occupants> entries;
    std::vector<std::pair<std::string, bool>> selected;
    unsigned nodes = 0;
    size_t bytes = 0;
    bool limit = false;

    bool proceed() const { return !keep_reading || keep_reading(context); }
};

std::string folded(std::string path) {
    for (char &c : path) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return path;
}
bool tree(Scan &scan, const std::string &root, const std::string &rel, bool flat,
          int owner, bool selected, unsigned depth) {
    if (!scan.proceed()) return false;
    DIR *d = opendir((root + rel).c_str());
    if (!d) return false;
    bool ok = false;
    while (scan.proceed()) {
        errno = 0;
        const dirent *entry = readdir(d);
        if (!entry) { ok = errno == 0; break; }
        const std::string name(entry->d_name);
        if (name == "." || name == ".." || (flat && iz_modset_flat_metadata(name.c_str()))) continue;
        const auto sub = rel + "/" + name;
        if (++scan.nodes > 8192 || (scan.bytes += sub.size()) > 1024 * 1024 || depth > 24 ||
            root.size() + sub.size() >= 0x300) {
            scan.limit = true;
            break;
        }
        struct stat st{};
        if (lstat((root + sub).c_str(), &st) || !(S_ISDIR(st.st_mode) || S_ISREG(st.st_mode))) {
            break;
        }
        const bool dir = S_ISDIR(st.st_mode);
        if (selected) scan.selected.emplace_back(sub, dir);
        if (owner >= 0) {
            auto &o = scan.entries[folded(sub)];
            if (dir) o.dir = true;
            else { ++o.files; o.last = owner; }
        }
        if (dir && !tree(scan, root, sub, false, owner, selected, depth + 1)) break;
    }
    return !closedir(d) && ok;
}
void read_about(const std::string &root, std::string &about) {
    const auto path = root + "/about.txt";
    struct stat st{};
    if (lstat(path.c_str(), &st) || !S_ISREG(st.st_mode)) return;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return;
    char bytes[513];
    const size_t n = std::fread(bytes, 1, sizeof bytes, f);
    if (!std::ferror(f)) {
        for (size_t i = 0; i < std::min(n, size_t(512)); ++i) {
            const unsigned char c = bytes[i];
            if (c > 31 && c != 127) about += static_cast<char>(c);
            else if (!about.empty() && about.back() != ' ') about += ' ';
        }
        if (n > 512) about += "...";
    }
    std::fclose(f);
}

bool inspect_pack(Scan &scan, IzModFiles &files, const std::string &name, int owner) {
    if (!scan.proceed()) return false;
    const auto root = files.data + "/modsets/" + name;
    const bool selected = name == files.selection;
    if (selected) read_about(root, files.about);
    struct stat st{};
    const bool flat = lstat((root + "/romfs").c_str(), &st) != 0;
    if ((flat ? errno == ENOENT : S_ISDIR(st.st_mode)) &&
        tree(scan, flat ? root : root + "/romfs", "", flat, owner, selected, 0)) return true;
    files.note = scan.limit ? "Inspection limit reached. Open fewer sets or a smaller pack to see the full result."
                            : "Could not inspect every file in " + name;
    return false;
}
}

IzModFiles *iz_modfiles_create(const char *data, int row) {
    if (!data || !*data || row < 0 || row >= iz_modsets_count()) return nullptr;
    auto *files = new (std::nothrow) IzModFiles;
    if (!files) return nullptr;
    files->data = data;
    files->selection = iz_modset_name(row);
    files->slot = iz_modsets_edit_binding();
    for (int i = 0; i < iz_modsets_count(); ++i) {
        if (iz_modset_selected(i)) files->enabled.emplace_back(iz_modset_name(i));
    }
    return files;
}

bool iz_modfiles_read(IzModFiles *files, IzModReadContinue keep_reading, void *context) {
    Scan scan{keep_reading, context, {}, {}};
    if (!scan.proceed()) return false;
    iz_modsets_matching_profile(files->data, files->enabled, files->slot, files->profile, keep_reading, context);
    bool selected_enabled = false;
    for (size_t i = 0; i < files->enabled.size(); ++i) {
        const auto &name = files->enabled[i];
        selected_enabled |= name == files->selection;
        if (!inspect_pack(scan, *files, name, static_cast<int>(i))) return false;
    }
    if (!selected_enabled && !inspect_pack(scan, *files, files->selection, -1)) return false;
    files->rows.reserve(scan.selected.size());
    unsigned conflicts = 0;
    for (const auto &item : scan.selected) {
        if (!scan.proceed()) return false;
        const auto key = folded(item.first);
        const auto match = scan.entries.find(key);
        const Occupants empty{};
        const auto &o = match == scan.entries.end() ? empty : match->second;
        bool incompatible = item.second ? o.files != 0 : o.dir;
        for (size_t pos = key.find('/', 1); !incompatible && pos != std::string::npos; pos = key.find('/', pos + 1)) {
            const auto parent = scan.entries.find(key.substr(0, pos));
            incompatible = parent != scan.entries.end() && parent->second.files;
        }
        if (item.second && !incompatible) continue;
        std::string status;
        if (incompatible) status = "File / folder conflict";
        else if (o.files > (selected_enabled ? 1u : 0u))
            status = "Active winner: " + files->enabled[o.last];
        if (!status.empty()) ++conflicts;
        files->rows.push_back({item.first.substr(1), status});
    }
    std::sort(files->rows.begin(), files->rows.end(), [](const FileRow &a, const FileRow &b) { return a.path < b.path; });
    files->note = std::to_string(files->rows.size()) + " entries  /  " + std::to_string(conflicts) + " overlapping";
    return true;
}

void iz_modfiles_free(IzModFiles *files) { delete files; }
const char *iz_modfiles_profile(const IzModFiles *files) { return files->profile; }
const char *iz_modfiles_note(const IzModFiles *files) { return files->note.c_str(); }
const char *iz_modfiles_about(const IzModFiles *files) { return files->about.c_str(); }
int iz_modfiles_count(const IzModFiles *files) { return static_cast<int>(files->rows.size()); }
const char *iz_modfiles_path(const IzModFiles *files, int row) { return files->rows.at(row).path.c_str(); }
const char *iz_modfiles_status(const IzModFiles *files, int row) { return files->rows.at(row).status.c_str(); }
