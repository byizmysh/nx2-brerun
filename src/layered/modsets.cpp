// SPDX-License-Identifier: GPL-2.0-or-later
#include "modsets.h"
#include "modimport.h"
#include "home_resources.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <set>
#include <string>
#include <sys/stat.h>
#include <utility>
#include <unistd.h>
#include <vector>
extern "C" {
#include "../settings.h"
}
#include "atmosphere_source.inc"

namespace {
using Names = std::set<std::string>;
struct Editor {
    std::string folder;
    Names installed, enabled;
    int bound_slot = 0;
    bool modified = false;
    std::vector<std::string> rows;
};
Editor editor;
struct HomeRow {
    std::string data, name;
    bool active, missing;
};
std::vector<HomeRow> home_rows;
struct SavedProfile {
    std::string name;
    int slot;
};
std::vector<SavedProfile> profiles;

bool valid_name(const std::string &name) {
    if (name.empty() || name == "." || name == ".." || name.size() > 0x300) return false;
    return std::none_of(name.begin(), name.end(), [](unsigned char ch) {
        return ch < 0x20 || ch == '/' || ch == '\\' || ch == ':';
    });
}

bool read_selection(const std::string &dir, Names &out, std::vector<std::string> *order = nullptr,
                    int *bound = nullptr, bool required = false, bool *present = nullptr) {
    const std::string path = dir + "/modsets.enabled";
    std::string source = path;
    struct stat st{};
    if (lstat(source.c_str(), &st)) {
        if (errno != ENOENT) return false;
        source += ".previous";
        if (lstat(source.c_str(), &st)) return !required && errno == ENOENT;
    }
    if (!S_ISREG(st.st_mode) || st.st_size > 256 * 1024) return false;
    FILE *f = std::fopen(source.c_str(), "rb");
    if (!f) return false;
    std::string line;
    bool ok = true, first = true;
    auto accept = [&]() {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        bool header = first && line.size() == 7 && line.compare(0, 6, "/slot=") == 0 &&
                      line[6] >= '1' && line[6] <= '9';
        first = false;
        if (header) { if (bound) *bound = line[6] - '0'; return true; }
        if (!valid_name(line)) return false;
        if (out.insert(line).second && order) order->push_back(line);
        return out.size() <= 1024;
    };
    for (int ch; (ch = std::fgetc(f)) != EOF;) {
        if (ch != '\n') {
            if (line.size() > 0x300) { ok = false; break; }
            line += static_cast<char>(ch);
            continue;
        }
        if (!accept()) { ok = false; break; }
        line.clear();
    }
    if (ok && !line.empty()) ok = accept();
    ok = ok && out.size() <= 1024 && !std::ferror(f);
    if (std::fclose(f)) ok = false;
    if (present) *present = ok;
    return ok;
}

bool directory(const std::string &path) {
    struct stat s{};
    return !lstat(path.c_str(), &s) && S_ISDIR(s.st_mode);
}
// Accept the same loose-resource layout as Atmosphere inside BreRun's game
// directory. Selection profiles add named packs after these base resources.
int local_romfs(const char *data) {
    const std::string root(data);
    const int resources = atmosphere_entry(root + "/romfs", true);
    if (resources <= 0) return resources;
    const int flags = atmosphere_entry(root + "/flags", true);
    if (flags < 0) return -1;
    const int disabled = flags ? atmosphere_entry(root + "/flags/fsmitm_disable.flag", false) : 0;
    return disabled < 0 ? -1 : !disabled;
}
// Both profile selection and launch must resolve the pack currently on the card.
const char *resource_directory(const std::string &root, std::string &path, bool &flat) {
    path = root;
    if (!directory(path)) return "Missing or unreadable mod folder";
    path += "/romfs";
    struct stat st{};
    flat = lstat(path.c_str(), &st) != 0;
    if ((flat && errno != ENOENT) || (!flat && !S_ISDIR(st.st_mode))) return "Invalid RomFS folder";
    if (flat) path = root;
    return nullptr;
}
} // namespace

int iz_modsets_enabled(const char *data) {
    Names enabled;
    IzAtmosphereMods atmosphere{};
    const int local = data && *data ? local_romfs(data) : -1;
    return local >= 0 && read_selection(data, enabled) && iz_atmosphere_inspect(data, &atmosphere) ?
        static_cast<int>(enabled.size()) + atmosphere_active(atmosphere) + local : -1;
}

int iz_modsets_visit(const char *data, const char *fallback, IzVisitModDir visit, void *context,
                     char *error, size_t capacity) {
    if (!error || !capacity) return -1;
    error[0] = 0;
    if (!iz_modarchive_recover(data, error, capacity)) return -1;
    return iz_modsets_inspect_roots(data, fallback, visit, context, error, capacity);
}

int iz_modsets_inspect_roots(const char *data, const char *fallback, IzVisitModDir visit, void *context,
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
    IzAtmosphereMods atmosphere{};
    if (!iz_atmosphere_inspect(data, &atmosphere)) {
        std::snprintf(error, capacity, "%s", atmosphere.message);
        return -1;
    }
    unsigned external = 0;
    if (atmosphere_active(atmosphere)) {
        const auto source = std::string(atmosphere.root) + "/romfs";
        if (!visit(context, source.c_str(), false)) {
            if (!error[0]) std::snprintf(error, capacity, "Could not apply Atmosphere RomFS: %s", source.c_str());
            return -1;
        }
        external = 1;
    }
    const int local = local_romfs(data);
    const auto loose = std::string(data) + "/romfs";
    if (local < 0 || (local && !visit(context,loose.c_str(),false))) {
        if (!error[0]) std::snprintf(error,capacity,"Could not apply the game's RomFS folder: %s",loose.c_str());
        return -1;
    }
    external += local;
    for (const auto &root : roots) {
        std::string path;
        bool flat;
        if (const char *why = resource_directory(root, path, flat)) {
            std::snprintf(error, capacity, "%s: %s", why, path.c_str());
            return -1;
        }
        if (!visit(context, path.c_str(), flat)) {
            if (!error[0]) std::snprintf(error, capacity, "Could not apply mod folder: %s", root.c_str());
            return -1;
        }
    }
    return static_cast<int>(roots.size()) + external;
}

static bool read_editor(const char *data, Editor &next) {
    if (!data || !*data || !iz_modarchive_recover(data, nullptr, 0) ||
        !read_selection(data, next.enabled, &next.rows, &next.bound_slot)) return false;
    next.folder = data;
    const auto parent = next.folder + "/modsets";
    if (DIR *d = opendir(parent.c_str())) {
        bool ok = true;
        for (;;) {
            errno = 0;
            const dirent *entry = readdir(d);
            if (!entry) { ok = errno == 0; break; }
            const std::string name(entry->d_name);
            if (!valid_name(name)) continue;
            struct stat status{};
            if (lstat((parent + "/" + name).c_str(), &status)) {
                if (errno == ENOENT) continue;
                ok = false;
                break;
            }
            if (S_ISDIR(status.st_mode)) next.installed.insert(name);
            if (next.installed.size() > 1024) { ok = false; break; }
        }
        if (closedir(d) || !ok) return false;
    } else if (errno != ENOENT) return false;
    for (const auto &name : next.installed)
        if (!next.enabled.count(name)) next.rows.push_back(name);
    return true;
}

bool iz_modsets_edit(const char *data) {
    Editor next;
    if (!read_editor(data, next)) return false;
    if (editor.folder != next.folder) profiles.clear();
    editor = std::move(next);
    return true;
}

bool iz_home_packs_edit(const char *data, const IzTitleDataCandidates *folders, uint64_t program) {
    Editor sources;
    if (!folders || !read_editor(data, sources)) return false;
    std::vector<HomeRow> next;
    std::map<std::string, size_t> local;
    for (const auto &name : sources.rows) {
        local.emplace(name, next.size());
        next.push_back({data, name, false, !sources.installed.count(name)});
    }
    struct ActiveRows {
        const char *data;
        const std::map<std::string, size_t> *local;
        std::vector<HomeRow> &rows;
    };
    for (size_t i = 0; i < folders->count; ++i) {
        const char *root = folders->paths[i];
        ActiveRows state{root, sources.folder == root ? &local : nullptr, next};
        if (!iz_home_visit_active_packs(root, program, [](void *context, const char *name) {
                auto &state = *static_cast<ActiveRows *>(context);
                if (state.local) {
                    const auto row = state.local->find(name);
                    if (row != state.local->end()) { state.rows[row->second].active = true; return; }
                }
                state.rows.push_back({state.data, name, true, false});
            }, &state)) return false;
    }
    home_rows = std::move(next);
    return true;
}

int iz_home_packs_count() { return static_cast<int>(home_rows.size()); }
IzHomePackRow iz_home_pack_at(int row) {
    if (row < 0 || row >= iz_home_packs_count()) return {};
    const auto &pack = home_rows[row];
    return {pack.data.c_str(), pack.name.c_str(), pack.active, pack.missing};
}
int iz_modsets_count() { return static_cast<int>(editor.rows.size()); }
const char *iz_modset_name(int row) { return editor.rows[row].c_str(); }
bool iz_modset_selected(int row) { return editor.enabled.count(editor.rows[row]) != 0; }
bool iz_modset_missing(int row) { return editor.installed.count(editor.rows[row]) == 0; }
void iz_modset_toggle(int row) {
    const auto &name = editor.rows[row];
    if (editor.enabled.erase(name)) editor.modified = true;
    else if (!iz_modset_missing(row)) { editor.enabled.insert(name); editor.modified = true; }
}
int iz_modset_move(int row, int direction) {
    if (row < 0 || row >= iz_modsets_count() || (direction != -1 && direction != 1)) return row;
    const int next = row + direction;
    if (next >= 0 && next < iz_modsets_count()) {
        std::swap(editor.rows[row], editor.rows[next]);
        editor.modified = true;
        return next;
    }
    return row;
}
static bool write_selection(const std::string &folder, const std::vector<std::string> &rows, const Names &enabled, int slot) {
    if (folder.empty() || (mkdir(folder.c_str(), 0777) && (errno != EEXIST || !directory(folder)))) return false;
    const auto path = folder + "/modsets.enabled", tmp = path + ".tmp", previous = path + ".previous";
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
    bool ok = !slot || std::fprintf(file, "/slot=%d\n", slot) >= 0;
    for (const auto &name : rows)
        if (enabled.count(name) && std::fprintf(file, "%s\n", name.c_str()) < 0) { ok = false; break; }
    ok = ok && !std::fflush(file) && !fsync(fileno(file));
    if (std::fclose(file)) ok = false;
    return iz_finish_config(path.c_str(), previous.c_str(), tmp.c_str(), active, ok);
}

bool iz_modsets_save() {
    if (!write_selection(editor.folder, editor.rows, editor.enabled, editor.bound_slot)) return false;
    editor.modified = false;
    return true;
}
bool iz_modset_disable_for_removal(const char *data, const char *name) {
    Editor next;
    if (!name || !valid_name(name) || !read_editor(data, next)) return false;
    if (next.enabled.erase(name) && !write_selection(next.folder, next.rows, next.enabled, next.bound_slot)) return false;
    editor = std::move(next);
    return true;
}
bool iz_modsets_dirty() { return editor.modified; }
int iz_modsets_edit_binding() { return editor.bound_slot; }
bool iz_modsets_unbind() {
    if (!write_selection(editor.folder, editor.rows, editor.enabled, 0)) return false;
    editor.bound_slot = 0;
    editor.modified = false;
    return true;
}
int iz_modsets_binding(const char *data) {
    int bound = 0;
    Names names;
    return data && *data && read_selection(data, names, nullptr, &bound) ? bound : -1;
}

int iz_modsets_rebind_if_set(const char *data, unsigned slot) {
    if (!data || !*data || slot < 1 || slot > 9) return -1;
    int current = 0;
    Names enabled;
    std::vector<std::string> order;
    if (!read_selection(data, enabled, &order, &current)) return -1;
    if (!current) return 0;
    if (current != static_cast<int>(slot) && !write_selection(data, order, enabled, slot)) return -1;
    return 1;
}

static std::string profile_root() { return editor.folder + "/modsets.profiles"; }
static bool profile_name(const std::string &name) {
    if (name.empty() || name.size() > 64 || name.front() == '.' || name.back() == '.' || name.back() == ' ') return false;
    if (!valid_name(name) || name.find_first_of("\"*?<>|") != std::string::npos) return false;
    std::string base = name.substr(0, name.find('.'));
    for (char &c : base) if (c >= 'a' && c <= 'z') c -= 32;
    return base != "AUX" && base != "CON" && base != "PRN" && base != "NUL" &&
        !(base.size() == 4 && (base.substr(0, 3) == "COM" || base.substr(0, 3) == "LPT") &&
          base[3] >= '0' && base[3] <= '9');
}
// A legacy selection stores order and slot, not the name of the profile that produced them.
void iz_modsets_matching_profile(const std::string &data, const std::vector<std::string> &order,
                                 int slot, char out[65], IzModReadContinue keep_reading, void *context) {
    out[0] = 0;
    const auto parent = data + "/modsets.profiles";
    struct stat st{};
    if (lstat(parent.c_str(), &st) || !S_ISDIR(st.st_mode)) return;
    DIR *d = opendir(parent.c_str());
    if (!d) return;
    bool certain = true;
    unsigned count = 0;
    while (!keep_reading || keep_reading(context)) {
        errno = 0;
        const dirent *entry = readdir(d);
        if (!entry) { certain = !errno; break; }
        std::string name(entry->d_name);
        if (!profile_name(name)) continue;
        const auto path = parent + "/" + name;
        if (lstat(path.c_str(), &st)) { certain = false; break; }
        if (!S_ISDIR(st.st_mode)) continue;
        Names names;
        std::vector<std::string> candidate;
        int other_slot = 0;
        if (++count > 128 || !read_selection(path, names, &candidate, &other_slot, true)) { certain = false; break; }
        if (other_slot == slot && order == candidate) {
            if (out[0]) { certain = false; break; }
            std::snprintf(out, 65, "%s", name.c_str());
        }
    }
    if (closedir(d) || !certain || (keep_reading && !keep_reading(context))) out[0] = 0;
}

void iz_modsets_request_report(const char *data, bool skip, bool fallback, char out[IZ_MOD_REPORT_CAP]) {
    std::string report;
    Names names;
    std::vector<std::string> order;
    int slot = 0;
    bool present = false;
    if (skip) {
        report = "User mods skipped for this launch";
    } else if (!data || !*data || !read_selection(data, names, &order, &slot, false, &present)) {
        report = "Selection unavailable";
    } else {
        char profile[65] = {};
        if (present) iz_modsets_matching_profile(data, order, slot, profile);
        if (profile[0]) report = std::string("Matching profile: ") + profile + "\n";
        if (order.empty()) {
            report += fallback ? "Fallback mods/ folder" : "No selected RomFS sets";
        } else {
            report += "Selected sets in priority order (last wins): " + std::to_string(order.size());
            size_t shown = 0;
            for (const auto &name : order) {
                if (report.size() + name.size() + 40 >= IZ_MOD_REPORT_CAP) break;
                report += "\n  " + std::to_string(++shown) + ". " + name;
            }
            if (shown != order.size())
                report += "\n  Additional sets: " + std::to_string(order.size() - shown);
        }
    }
    if (!skip && data && *data) {
        IzAtmosphereMods atmosphere{};
        if (!iz_atmosphere_inspect(data, &atmosphere)) report += "\nAtmosphere: source unavailable";
        else if (atmosphere_active(atmosphere))
            report += "\nAtmosphere RomFS (before local sets): " + std::string(atmosphere.root) + "/romfs";
        else if (atmosphere.present)
            report += atmosphere.enabled ? "\nAtmosphere RomFS: no active resources" : "\nAtmosphere RomFS: disabled in BreRun";
        const int local = local_romfs(data);
        if (local < 0) report += "\nGame RomFS: source unavailable";
        else if (local) report += "\nGame RomFS (before named sets): " + std::string(data) + "/romfs";
    }
    std::snprintf(out, IZ_MOD_REPORT_CAP, "%s", report.c_str());
}

bool iz_modsets_summary(const char *data, IzModSummary *out) {
    if (!data || !*data || !out) return false;
    *out = {};
    Names names;
    std::vector<std::string> order;
    bool present = false;
    if (!read_selection(data, names, &order, &out->slot, false, &present)) return false;
    out->count = static_cast<unsigned>(order.size());
    std::string first;
    for (size_t i = 0; i < order.size(); ++i) {
        struct stat st{};
        if (lstat((std::string(data) + "/modsets/" + order[i]).c_str(), &st)) {
            if (errno != ENOENT) return false;
            out->missing = true;
        } else if (!S_ISDIR(st.st_mode)) out->missing = true;
        if (i < 2) { if (i) first += ", "; first += order[i]; }
    }
    std::snprintf(out->names, sizeof out->names, "%s", first.c_str());
    if (order.empty()) {
        struct stat st{};
        if (!lstat((std::string(data) + "/mods").c_str(), &st)) {
            if (!S_ISDIR(st.st_mode)) return false;
            out->fallback = true;
        } else if (errno != ENOENT) return false;
    }
    if (present) iz_modsets_matching_profile(data, order, out->slot, out->profile);
    IzAtmosphereMods atmosphere{};
    if (!iz_atmosphere_inspect(data, &atmosphere)) return false;
    const int local = local_romfs(data);
    if (local < 0) return false;
    if (atmosphere_active(atmosphere) || local) {
        std::string label = atmosphere_active(atmosphere) ? "Atmosphere" : "";
        if (local) { if (!label.empty()) label += ", "; label += "romfs/"; }
        label += !order.empty() ? ", " + order.front() : out->fallback ? ", mods/" : "";
        std::snprintf(out->names, sizeof out->names, "%s", label.c_str());
        out->count += atmosphere_active(atmosphere) + local + out->fallback;
    }
    return true;
}

bool iz_modprofiles_list() {
    const auto parent = profile_root();
    struct stat st{};
    if (lstat(parent.c_str(), &st)) {
        if (errno != ENOENT) return false;
        profiles.clear();
        return true;
    }
    if (!S_ISDIR(st.st_mode)) return false;
    DIR *d = opendir(parent.c_str());
    if (!d) return false;
    std::vector<SavedProfile> next;
    bool ok = true;
    for (;;) {
        errno = 0;
        const dirent *entry = readdir(d);
        if (!entry) { ok = !errno; break; }
        const std::string name(entry->d_name);
        if (!profile_name(name)) continue;
        if (lstat((parent + "/" + name).c_str(), &st)) {
            if (errno == ENOENT) continue;
            ok = false;
            break;
        }
        if (!S_ISDIR(st.st_mode)) continue;
        if (next.size() >= 128) { ok = false; break; }
        next.push_back({name, -1});
    }
    if (closedir(d) || !ok) return false;
    std::sort(next.begin(), next.end(), [](const SavedProfile &a, const SavedProfile &b) { return a.name < b.name; });
    for (auto &profile : next) {
        Names names;
        int slot = 0;
        if (read_selection(parent + "/" + profile.name, names, nullptr, &slot, true)) profile.slot = slot;
    }
    profiles.swap(next);
    return true;
}
int iz_modprofiles_count() { return static_cast<int>(profiles.size()); }
const char *iz_modprofile_name(int row) {
    return row >= 0 && row < iz_modprofiles_count() ? profiles[row].name.c_str() : "";
}
int iz_modprofile_slot(int row) {
    return row >= 0 && row < iz_modprofiles_count() ? profiles[row].slot : -1;
}
bool iz_modprofile_save(const char *label, int slot, bool replace) {
    if (!label || !profile_name(label) || slot < 0 || slot > 9 || editor.folder.empty()) return false;
    if (mkdir(editor.folder.c_str(), 0777) && (errno != EEXIST || !directory(editor.folder))) return false;
    const auto parent = profile_root();
    if (mkdir(parent.c_str(), 0777) && (errno != EEXIST || !directory(parent))) return false;
    const std::string name(label), dest = parent + "/" + name;
    if (!iz_modprofiles_list()) return false;
    const auto match = std::find_if(profiles.begin(), profiles.end(),
        [&](const SavedProfile &other) { return !strcasecmp(other.name.c_str(), name.c_str()); });
    if (replace ? match == profiles.end() || match->name != name : match != profiles.end()) return false;
    if (!replace && (profiles.size() >= 128 || mkdir(dest.c_str(), 0777))) return false;
    const bool ok = write_selection(dest, editor.rows, editor.enabled, slot);
    if (!ok && !replace) rmdir(dest.c_str());
    return ok && iz_modprofiles_list();
}
bool iz_modprofile_apply(int row) {
    if (row < 0 || row >= iz_modprofiles_count()) return false;
    Names names;
    std::vector<std::string> order;
    int slot = 0;
    if (!read_selection(profile_root() + "/" + profiles[row].name, names, &order, &slot, true)) return false;
    for (const auto &name : names) {
        std::string path;
        bool flat;
        if (resource_directory(editor.folder + "/modsets/" + name, path, flat)) return false;
    }
    if (!write_selection(editor.folder, order, names, slot)) return false;
    editor.installed.insert(names.begin(), names.end());
    for (const auto &name : editor.installed) if (!names.count(name)) order.push_back(name);
    editor.rows.swap(order); editor.enabled.swap(names); editor.bound_slot = slot;
    editor.modified = false;
    return true;
}
bool iz_modprofile_delete(int row) {
    if (row < 0 || row >= iz_modprofiles_count()) return false;
    const auto dir = profile_root() + "/" + profiles[row].name;
    for (const char *file : {"modsets.enabled.previous", "modsets.enabled.tmp", "modsets.enabled"}) {
        const auto path = dir + "/" + file;
        if (unlink(path.c_str()) && errno != ENOENT) return false;
    }
    return !rmdir(dir.c_str()) && iz_modprofiles_list();
}
