// SPDX-License-Identifier: GPL-2.0-or-later
#include "modsets.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <map>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace {
struct FileRow { std::string path, status; };
struct Occupants { int last = -1; unsigned files = 0; bool dir = false; };
struct Scan {
    std::map<std::string, Occupants> entries;
    std::vector<std::pair<std::string, bool>> selected;
    unsigned nodes = 0;
    size_t bytes = 0;
};
std::vector<FileRow> rows;
std::string note, about;
char matched_profile[65];

std::string folded(std::string path) {
    for (char &c : path) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return path;
}
bool tree(Scan &scan, const std::string &root, const std::string &rel, bool flat,
          int owner, bool selected, unsigned depth) {
    DIR *d = opendir((root + rel).c_str());
    if (!d) return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        const dirent *entry = readdir(d);
        if (!entry) { ok = errno == 0; break; }
        const std::string name(entry->d_name);
        if (name == "." || name == ".." || (flat && iz_modset_flat_metadata(name.c_str()))) continue;
        const auto sub = rel + "/" + name;
        if (++scan.nodes > 8192 || (scan.bytes += sub.size()) > 1024 * 1024 || depth > 24 ||
            root.size() + sub.size() >= 0x300) {
            note = "Inspection limit reached. Open fewer sets or a smaller pack to see the full result.";
            ok = false; break;
        }
        struct stat st{};
        if (lstat((root + sub).c_str(), &st) || !(S_ISDIR(st.st_mode) || S_ISREG(st.st_mode))) {
            ok = false; break;
        }
        const bool dir = S_ISDIR(st.st_mode);
        if (selected) scan.selected.emplace_back(sub, dir);
        if (iz_modset_selected(owner)) {
            auto &o = scan.entries[folded(sub)];
            if (dir) o.dir = true;
            else { ++o.files; o.last = owner; }
        }
        if (dir && !tree(scan, root, sub, false, owner, selected, depth + 1)) { ok = false; break; }
    }
    return !closedir(d) && ok;
}
void read_about(const std::string &root) {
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
}
bool iz_modfiles_read(const char *data, int row) {
    iz_modsets_editor_profile(matched_profile);
    rows.clear(); about.clear(); note.clear();
    if (!data || row < 0 || row >= iz_modsets_count()) return false;
    Scan scan;
    for (int i = 0; i < iz_modsets_count(); ++i) {
        if (i != row && !iz_modset_selected(i)) continue;
        const auto root = std::string(data) + "/modsets/" + iz_modset_name(i);
        if (i == row) read_about(root);
        struct stat st{};
        const bool flat = lstat((root + "/romfs").c_str(), &st) != 0;
        if ((flat && errno != ENOENT) || (!flat && !S_ISDIR(st.st_mode)) ||
            !tree(scan, flat ? root : root + "/romfs", "", flat, i, i == row, 0)) {
            if (note.empty()) note = std::string("Could not inspect every file in ") + iz_modset_name(i);
            return false;
        }
    }
    unsigned conflicts = 0;
    for (const auto &item : scan.selected) {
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
        else if (o.files > (iz_modset_selected(row) ? 1u : 0u))
            status = std::string("Active winner: ") + iz_modset_name(o.last);
        if (!status.empty()) ++conflicts;
        rows.push_back({item.first.substr(1), status});
    }
    std::sort(rows.begin(), rows.end(), [](const FileRow &a, const FileRow &b) { return a.path < b.path; });
    note = std::to_string(rows.size()) + " entries  /  " + std::to_string(conflicts) + " overlapping";
    return true;
}
const char *iz_modfiles_profile() { return matched_profile; }
const char *iz_modfiles_note() { return note.c_str(); }
const char *iz_modfiles_about() { return about.c_str(); }
int iz_modfiles_count() { return static_cast<int>(rows.size()); }
const char *iz_modfiles_path(int row) { return rows.at(row).path.c_str(); }
const char *iz_modfiles_status(int row) { return rows.at(row).status.c_str(); }
