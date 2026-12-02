// SPDX-License-Identifier: GPL-2.0-or-later
#include "modsets.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
extern "C" {
#include "../settings.h"
}

namespace {
using Names = std::set<std::string>;
struct Editor {
    std::string folder;
    Names installed, enabled;
    std::vector<std::string> rows;
};
Editor editor;

bool valid_name(const std::string &name) {
    if (name.empty() || name == "." || name == ".." || name.size() > 0x300) return false;
    return std::none_of(name.begin(), name.end(), [](unsigned char ch) {
        return ch < 0x20 || ch == '/' || ch == '\\' || ch == ':';
    });
}

bool read_selection(const std::string &dir, Names &out, std::vector<std::string> *order = nullptr) {
    const std::string path = dir + "/modsets.enabled";
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f && errno == ENOENT) f = std::fopen((path + ".previous").c_str(), "rb");
    if (!f) return errno == ENOENT;
    std::string line;
    bool ok = true;
    for (int ch; (ch = std::fgetc(f)) != EOF;) {
        if (ch != '\n') {
            if (line.size() > 0x300) { ok = false; break; }
            line += static_cast<char>(ch);
            continue;
        }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!valid_name(line)) { ok = false; break; }
        if (out.insert(line).second && order) order->push_back(line);
        if (out.size() > 1024) { ok = false; break; }
        line.clear();
    }
    if (!line.empty()) {
        ok = ok && valid_name(line);
        if (ok && out.insert(line).second && order) order->push_back(line);
    }
    ok = ok && out.size() <= 1024 && !std::ferror(f);
    std::fclose(f);
    return ok;
}

bool directory(const std::string &path) {
    struct stat s{};
    return !lstat(path.c_str(), &s) && S_ISDIR(s.st_mode);
}
} // namespace

int iz_modsets_enabled(const char *data) {
    Names enabled;
    return data && *data && read_selection(data, enabled) ? static_cast<int>(enabled.size()) : -1;
}

int iz_modsets_visit(const char *data, const char *fallback, IzVisitModDir visit, void *context,
                     char *error, size_t capacity) {
    if (!error || capacity == 0) return -1;
    error[0] = 0;
    Names enabled;
    std::vector<std::string> order;
    if (!data || !*data || !read_selection(data, enabled, &order)) {
        std::snprintf(error, capacity, "Could not read the game's mod set selection.");
        return -1;
    }
    std::vector<std::string> roots;
    for (const auto &name : order) roots.emplace_back(std::string(data) + "/modsets/" + name);
    if (roots.empty() && fallback && *fallback) roots.emplace_back(fallback);
    for (const auto &root : roots) {
        if (!directory(root)) {
            std::snprintf(error, capacity, "Missing or unreadable mod folder: %s", root.c_str());
            return -1;
        }
        const std::string romfs = root + "/romfs";
        struct stat st{};
        const bool flat = lstat(romfs.c_str(), &st) != 0;
        if ((flat && errno != ENOENT) || (!flat && !S_ISDIR(st.st_mode))) {
            std::snprintf(error, capacity, "Invalid RomFS folder: %s", romfs.c_str());
            return -1;
        }
        if (!visit(context, flat ? root.c_str() : romfs.c_str(), flat)) {
            if (!error[0]) std::snprintf(error, capacity, "Could not apply mod folder: %s", root.c_str());
            return -1;
        }
    }
    return static_cast<int>(roots.size());
}

bool iz_modsets_edit(const char *data) {
    editor = {};
    if (!data || !*data || !read_selection(data, editor.enabled, &editor.rows)) return false;
    editor.folder = data;
    const auto parent = editor.folder + "/modsets";
    if (DIR *d = opendir(parent.c_str())) {
        bool ok = true;
        for (;;) {
            errno = 0;
            const dirent *entry = readdir(d);
            if (!entry) { ok = errno == 0; break; }
            const std::string name(entry->d_name);
            if (valid_name(name) && directory(parent + "/" + name)) editor.installed.insert(name);
            if (editor.installed.size() > 1024) { ok = false; break; }
        }
        closedir(d);
        if (!ok) return false;
    } else if (errno != ENOENT) return false;
    for (const auto &name : editor.installed)
        if (!editor.enabled.count(name)) editor.rows.push_back(name);
    return true;
}

int iz_modsets_count() { return static_cast<int>(editor.rows.size()); }
const char *iz_modset_name(int row) { return editor.rows[row].c_str(); }
bool iz_modset_selected(int row) { return editor.enabled.count(editor.rows[row]) != 0; }
bool iz_modset_missing(int row) { return editor.installed.count(editor.rows[row]) == 0; }
void iz_modset_toggle(int row) {
    const auto &name = editor.rows[row];
    if (!editor.enabled.erase(name) && !iz_modset_missing(row)) editor.enabled.insert(name);
}
int iz_modset_move(int row, int direction) {
    if (row < 0 || row >= iz_modsets_count() || (direction != -1 && direction != 1)) return row;
    const int next = row + direction;
    if (next >= 0 && next < iz_modsets_count()) {
        std::swap(editor.rows[row], editor.rows[next]);
        return next;
    }
    return row;
}
bool iz_modsets_save() {
    if (editor.folder.empty() || (mkdir(editor.folder.c_str(), 0777) && errno != EEXIST)) return false;
    const auto path = editor.folder + "/modsets.enabled", tmp = path + ".tmp", previous = path + ".previous";
    struct stat st{};
    const bool active = !lstat(path.c_str(), &st);
    if (active ? !S_ISREG(st.st_mode) : errno != ENOENT) return false;
    if (!lstat(tmp.c_str(), &st)) {
        if (!S_ISREG(st.st_mode) || unlink(tmp.c_str())) return false;
    } else if (errno != ENOENT) return false;
    const int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return false;
    FILE *file = fdopen(fd, "wb");
    if (!file) { close(fd); unlink(tmp.c_str()); return false; }
    bool ok = true;
    for (const auto &name : editor.rows)
        if (editor.enabled.count(name) && std::fprintf(file, "%s\n", name.c_str()) < 0) { ok = false; break; }
    ok = ok && !std::fflush(file) && !fsync(fileno(file));
    if (std::fclose(file)) ok = false;
    return iz_finish_config(path.c_str(), previous.c_str(), tmp.c_str(), active, ok);
}
