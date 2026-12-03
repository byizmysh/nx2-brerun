#include "layered/save_slot.h"
#include "settings.h"
#include "save_history.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static bool decimal(const char *start, const char *end, unsigned max, unsigned *out) {
    if (start == end) return false;
    unsigned value = 0;
    while (start != end) {
        const unsigned digit = (unsigned)(*start++ - '0');
        if (digit > 9 || value > (max - digit) / 10) return false;
        value = 10 * value + digit;
    }
    *out = value;
    return true;
}

bool iz_sibling_path(const char *self, const char *leaf, char *out, size_t capacity) {
    const char *slash = self ? strrchr(self, '/') : NULL;
    if (!slash || !slash[1]) return false;
    const size_t parent = (size_t)(slash - self) + 1;
    const size_t length = strlen(leaf);
    if (parent >= capacity || length >= capacity - parent) return false;
    memcpy(out, self, parent);
    memcpy(out + parent, leaf, length + 1);
    return true;
}

#include "install_layout.h"
#define IZ2S_MARKER "sdmc:/iz2s/iz2sciv-sd-manifest.json"

#include "iz2s_marker.inc"

const char *iz_install_root(void) {
#ifdef __SWITCH__
    static atomic_int layout = 0;
    int selected = atomic_load(&layout);
    if (!selected) {
        struct stat st;
        // An early call before SD mount must not freeze the default profile.
        if (stat("sdmc:/", &st) || !S_ISDIR(st.st_mode)) return KAIHEN_APP_ROOT;
        const int detected = iz2s_marker() ? 2 : 1;
        int empty = 0;
        atomic_compare_exchange_strong(&layout, &empty, detected);
        selected = atomic_load(&layout);
    }
    return selected == 2 ? IZ2S_APP_ROOT : KAIHEN_APP_ROOT;
#else
    // Host filesystem tests switch between independent card layouts in one process.
    return iz2s_marker() ? IZ2S_APP_ROOT : KAIHEN_APP_ROOT;
#endif
}

static bool app_root(const char *self, char *out, size_t capacity, bool *standard) {
#ifdef IZ_BRERUN_TEST_INSTALL
    // A cached or missing launch path from an older menu must still select the test pair.
    (void)self;
    *standard = true;
#else
    // Both menus may omit the SD prefix or pass only the packaged filename.
    *standard = !self || !*self || !strcasecmp(self, "launcher.nro") || !strcasecmp(self, IZ_INSTALL_FOLDER ".nro");
    if (!*standard) {
        if (!iz_sibling_path(self, "", out, capacity)) return false;
        const size_t n = strlen(out);
        const bool sdmc = !strncasecmp(out, "sdmc:/", 6);
        if (n > 1 && (n != 6 || !sdmc)) out[n - 1] = 0;
        const char *relative = sdmc ? out + 6 : out + (*out == '/');
        *standard = !strcasecmp(relative, IZ2S_APP_ROOT + 6) || !strcasecmp(relative, KAIHEN_APP_ROOT + 6);
        if (!*standard) return true;
    }
#endif
    const int n = snprintf(out, capacity, "%s", iz_install_root());
    return n >= 0 && (size_t)n < capacity;
}

bool iz_app_data_path(const char *self, const char *leaf, char *out, size_t capacity) {
    char root[704];
    bool standard;
    if (!leaf || !app_root(self, root, sizeof root, &standard)) return false;
    const int n = snprintf(out, capacity, "%s%s%s", root,
                           *leaf && root[strlen(root) - 1] != '/' ? "/" : "", leaf);
    return n >= 0 && (size_t)n < capacity;
}

bool iz_save_module_path(char *path, size_t capacity, uint64_t *bytes) {
    const char *selected = iz_install_root();
    const char *other = !strcmp(selected, IZ2S_APP_ROOT) ? KAIHEN_APP_ROOT : IZ2S_APP_ROOT;
    const char *roots[] = {selected, other};
    for (unsigned i = 0; i < sizeof roots / sizeof *roots; ++i) {
        const int length = snprintf(path, capacity, "%s/standin.nso", roots[i]);
        if (length < 0 || (size_t)length >= capacity) {
            errno = ENAMETOOLONG;
            return false;
        }
        struct stat st;
        if (lstat(roots[i], &st)) {
            if (errno == ENOENT) continue;
            return false;
        }
        if (!S_ISDIR(st.st_mode)) {
            errno = ENOTDIR;
            return false;
        }
        if (lstat(path, &st)) {
            if (errno == ENOENT) continue;
            return false;
        }
        if (!S_ISREG(st.st_mode)) {
            errno = EINVAL;
            return false;
        }
        if (bytes) *bytes = st.st_size > 0 ? (uint64_t)st.st_size : 0;
        return true;
    }
    return false;
}

bool iz_app_data_prepare(const char *self) {
    char root[704];
    if (!iz_app_data_path(self, "contents", root, sizeof root)) return false;
    for (char *p = root + (!strncmp(root, "sdmc:/", 6) ? 6 : 1);; ++p) {
        if (*p && *p != '/') continue;
        const char saved = *p;
        *p = 0;
        struct stat st;
        const bool ok = !mkdir(root, 0777) || (errno == EEXIST && !lstat(root, &st) && S_ISDIR(st.st_mode));
        *p = saved;
        if (!ok) return false;
        if (!saved) return true;
    }
}

static int directory_entries(const char *path) {
    DIR *dir = opendir(path);
    if (!dir) return -1;
    int result = 0;
    errno = 0;
    for (struct dirent *entry; (entry = readdir(dir));) {
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) { result = 1; break; }
    }
    if (!result && errno) result = -1;
    if (closedir(dir)) result = -1;
    return result;
}

static int slot_progress(const char *path) {
    DIR *dir = opendir(path);
    if (!dir) return -1;
    int progress = 0;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) progress = -1; break; }
        const char *name = entry->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..") || !strncmp(name, ".brerun-", 8)) continue;
        char child[1024];
        const int n = snprintf(child, sizeof child, "%s/%s", path, name);
        struct stat st;
        if (n < 0 || n >= (int)sizeof child || lstat(child, &st)) { progress = -1; break; }
        if (S_ISREG(st.st_mode)) { progress = 1; break; }
        if (!S_ISDIR(st.st_mode)) { progress = -1; break; }
        // Account UID directories are created before the first write. An empty
        // one, like the audit report itself, must not outrank an older save.
        progress = directory_entries(child);
        if (progress) break;
    }
    if (closedir(dir)) progress = -1;
    return progress;
}

static int game_directory_score(const char *path, bool alternate_install) {
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    if (!S_ISDIR(st.st_mode)) return -1;
    DIR *dir = opendir(path);
    if (!dir) return -1;
    int score = 0;
    char slot[768];
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) score = -1; break; }
        const char *name = entry->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
        if (!score) score = 1;
        if (strcmp(name, "save") && !iz_layered_slot_number(name)) continue;
        const int n = snprintf(slot, sizeof slot, "%s/%s", path, name);
        if (n < 0 || n >= (int)sizeof slot) { score = -1; break; }
        int inspected;
        if (alternate_install && !strcmp(name, "save-lfs")) {
            // Only a live slot can pull a game across installations. The current
            // installation can retain its own data alongside archived slot 1.
            if ((size_t)n + sizeof "-1" > sizeof slot) { score = -1; break; }
            memcpy(slot + n, "-1", sizeof "-1");
            inspected = lstat(slot, &st);
            if (inspected && errno == ENOENT) {
                slot[n] = '\0';
                inspected = lstat(slot, &st);
            }
        } else {
            inspected = lstat(slot, &st);
        }
        if (inspected || !S_ISDIR(st.st_mode)) { score = -1; break; }
        const int saved = slot_progress(slot);
        if (saved < 0) { score = -1; break; }
        if (saved) { score = 3; break; }
        score = 2; // An older empty slot still outranks a newly created log directory.
    }
    if (closedir(dir)) score = -1;
    return score;
}

bool iz_title_data_candidates(const char *self, uint64_t title, const char *prefix, const char *suffix,
                              bool layered_compat, IzTitleDataCandidates *out) {
    title &= ~UINT64_C(0xfff);
    if (!title) return false;
    char root[704];
    bool standard;
    if (!app_root(self, root, sizeof root, &standard)) return false;
    const char *roots[2] = {root, !strcmp(root, IZ2S_APP_ROOT) ? KAIHEN_APP_ROOT : IZ2S_APP_ROOT};
    out->count = 0;
    out->primary_count = layered_compat ? 3 : 2;
    for (unsigned r = 0; r < (standard ? 2u : 1u); ++r) {
        for (unsigned layout = 0; layout < out->primary_count; ++layout) {
            char *candidate = out->paths[out->count];
            const size_t room = sizeof out->paths[0];
            const char *separator = roots[r][strlen(roots[r]) - 1] == '/' ? "" : "/";
            const int n = !layout ? snprintf(candidate, room, "%s%scontents/%016llX", roots[r], separator,
                                             (unsigned long long)title) :
                snprintf(candidate, room, "%s%s%s%016llx%s", roots[r], separator, prefix,
                         (unsigned long long)title, layered_compat ? (layout == 2 ? suffix : "") : suffix);
            if (n < 0 || (size_t)n >= room) return false;
            ++out->count;
        }
    }
    return true;
}

bool iz_title_data_path(const char *self, uint64_t title, const char *prefix, const char *suffix,
                        bool layered_compat, char *out, size_t capacity) {
    IzTitleDataCandidates candidates;
    if (!iz_title_data_candidates(self, title, prefix, suffix, layered_compat, &candidates)) return false;
    size_t chosen = 0;
    int best = -1;
    /* A real slot outranks a newly created diagnostics/settings directory.
       Ties prefer the selected installation, then contents/<TitleID>.
       Reuse the whole old directory; never copy or merge account/save trees. */
    for (size_t i = 0; i < candidates.count; ++i) {
        const int score = game_directory_score(candidates.paths[i], i >= candidates.primary_count);
        if (score < 0) return false;
        if (score > best) { best = score; chosen = i; }
    }
    const char *selected = candidates.paths[chosen];
    const size_t length = strlen(selected);
    if (length >= capacity) return false;
    memcpy(out, selected, length + 1);
    return true;
}

/* Keep the launcher's chosen folder first. Preserve access to snapshots in an
 * earlier installation even when its writable slot has since been removed. */
bool iz_save_history_roots(const char *self, uint64_t title, bool switch1,
                           char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH], size_t *count) {
    char local[IZ_HISTORY_PATH];
    bool standard;
    *count = 0;
    const char *prefix = switch1 ? "nsz-" : "nup-";
    const char *suffix = switch1 ? "-layeredfs" : "";
    if (!app_root(self, local, sizeof local, &standard) ||
        !iz_title_data_path(self, title, prefix, suffix, switch1, roots[0], IZ_HISTORY_PATH)) return false;
    *count = 1;
    const char *installs[] = {local, !strcmp(local, KAIHEN_APP_ROOT) ? IZ2S_APP_ROOT : KAIHEN_APP_ROOT,
#ifndef IZ_BRERUN_TEST_INSTALL
                              "sdmc:/iz2s/modules/nx-brerun",
#endif
    };
    for (size_t i = 0; i < (standard ? sizeof installs / sizeof installs[0] : 1u); ++i) {
        for (size_t layout = 0; layout < (switch1 ? 3u : 2u); ++layout) {
            char path[IZ_HISTORY_PATH];
            const char *separator = installs[i][strlen(installs[i])-1] == '/' ? "" : "/";
            const int n = !layout ? snprintf(path, sizeof path, "%s%scontents/%016llX", installs[i], separator,
                                             (unsigned long long)(title & ~UINT64_C(0xfff))) :
                snprintf(path, sizeof path, "%s%s%s%016llx%s", installs[i], separator, prefix,
                         (unsigned long long)(title & ~UINT64_C(0xfff)), layout == 2 ? suffix : "");
            if (n < 0 || (size_t)n >= sizeof path) return false;
            size_t j = 0;
            while (j < *count && strcmp(roots[j], path)) ++j;
            if (j != *count) continue;
            struct stat st;
            if (lstat(path, &st)) { if (errno == ENOENT) continue; return false; }
            if (!S_ISDIR(st.st_mode) || *count >= IZ_HISTORY_ROOTS) return false;
            strcpy(roots[(*count)++], path);
        }
    }
    return true;
}

static bool readable_key_file(const char *path) {
    struct stat info;
    if (stat(path, &info) || !S_ISREG(info.st_mode) || info.st_size <= 0) return false;
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    fclose(file);
    return true;
}

bool iz_find_import_keys(const char *self, char *out, size_t capacity) {
    static const char *const paths[] = {
        "sdmc:/iz2s/modules/nx2-brerun/prod.keys",
        "sdmc:/switch/nx2-brerun/prod.keys",
        "sdmc:/switch/prod.keys",
    };
    if (iz_app_data_path(self, "prod.keys", out, capacity) && readable_key_file(out)) return true;
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        const size_t length = strlen(paths[i]);
        if (length >= capacity || !readable_key_file(paths[i])) continue;
        memcpy(out, paths[i], length + 1);
        return true;
    }
    if (capacity) out[0] = '\0';
    return false;
}

bool iz_game_data_path(const char *self, uint64_t title, char *out, size_t capacity) {
    return iz_title_data_path(self, title, "nup-", "", false, out, capacity);
}

bool iz_game_save_path(const char *self, uint64_t title, char *out, size_t capacity) {
    if (capacity < sizeof(IZ_SAVE_SUFFIX) ||
        !iz_game_data_path(self, title, out, capacity - sizeof(IZ_SAVE_SUFFIX) + 1)) return false;
    strcat(out, IZ_SAVE_SUFFIX);
    return true;
}

static bool save_component(const char *name, size_t length) {
    if (!length || (length == 1 && name[0] == '.') || (length == 2 && !memcmp(name, "..", 2)))
        return false;
    return !memchr(name, '/', length) && !memchr(name, '\\', length) && !memchr(name, ':', length);
}

bool iz_save_child_path(const char *root, const char *parent, const char *name, bool layered, char *out, size_t capacity) {
    const size_t root_size = strlen(root);
    const char *leaf = strrchr(root, '/');
    if (!leaf || strncmp(root, "sdmc:/", 6) ||
        (strcmp(leaf, IZ_SAVE_SUFFIX) && !(layered && iz_layered_slot_number(leaf + 1))) ||
        strncmp(parent, root, root_size) || (parent[root_size] && parent[root_size] != '/') ||
        !save_component(name, strlen(name))) return false;
    for (const char *part = parent + 6;;) {
        const char *slash = strchr(part, '/');
        if (!save_component(part, slash ? (size_t)(slash - part) : strlen(part))) return false;
        if (!slash) break;
        part = slash + 1;
    }
    const int length = snprintf(out, capacity, "%s/%s", parent, name);
    return length > 0 && (size_t)length < capacity;
}

enum { CONFIG_LINE = 128 };

static const IzGameSettings default_game_settings = {
    .room = IZ_ROOM_DEFAULT_MIB, .language = IZ_LANGUAGE_DEFAULT, .dlc_enabled = true,
};

static char *next_value(FILE *file, const char *key, char line[CONFIG_LINE]) {
    const size_t key_size = strlen(key);
    while (fgets(line, CONFIG_LINE, file)) {
        char *start = line;
        while (isspace((unsigned char)*start)) ++start;
        if (strncmp(start, key, key_size)) continue;
        start += key_size;
        while (isspace((unsigned char)*start)) ++start;
        if (*start++ != '=') continue;
        while (isspace((unsigned char)*start)) ++start;
        char *end = strchr(start, '#');
        if (!end) end = start + strlen(start);
        while (end > start && isspace((unsigned char)end[-1])) --end;
        *end = 0;
        return start;
    }
    return NULL;
}

static unsigned read_number(FILE *file, const char *key, unsigned min, unsigned max, unsigned fallback) {
    if (!file) return fallback;
    char line[CONFIG_LINE];
    for (char *start; (start = next_value(file, key, line));) {
        unsigned value;
        if (decimal(start, start + strlen(start), max, &value) && value >= min)
            fallback = value;
    }
    fclose(file);
    return fallback;
}

static FILE *open_config_folder(const char *folder) {
    char path[736];
    snprintf(path, sizeof(path), "%s/loader.cfg", folder);
    FILE *file = fopen(path, "r");
    if (file || errno != ENOENT) return file;
    snprintf(path, sizeof(path), "%s/loader.cfg.previous", folder);
    return fopen(path, "r");
}

static bool config_data_path(const char *self, uint64_t title, bool switch1, char *out, size_t capacity) {
#ifdef IZ_HAS_SWITCH1
    if (switch1) return iz_switch1_data_location(self, title, out, capacity);
#else
    (void)switch1;
#endif
    return iz_game_data_path(self, title, out, capacity);
}

static FILE *open_game_config(const char *self, uint64_t title, bool switch1) {
    char folder[704];
    if (!config_data_path(self, title, switch1, folder, sizeof(folder))) return NULL;
    FILE *file = open_config_folder(folder);
#ifdef IZ_HAS_SWITCH1
    if (switch1 && !file && errno == ENOENT && iz_switch1_legacy_location(title, folder, sizeof folder))
        file = open_config_folder(folder);
#endif
    return file;
}

unsigned iz_game_room(const char *self, uint64_t title) {
    return read_number(open_game_config(self, title, false), "room", IZ_ROOM_DEFAULT_MIB,
                       IZ_ROOM_MAX_MIB, default_game_settings.room);
}

#ifdef IZ_HAS_SWITCH1
unsigned iz_switch1_room(const char *self, uint64_t title) {
    return read_number(open_game_config(self, title, true), "room", IZ_ROOM_DEFAULT_MIB,
                       IZ_ROOM_MAX_MIB, iz_default_game_settings(title, true).room);
}
#endif

static unsigned read_exefs_budget(FILE *file, unsigned budget) {
    if (!file) return budget;
    char line[CONFIG_LINE];
    for (const char *value; (value = next_value(file, "exefs", line));) {
        unsigned mib;
        if (!strcmp(value, "auto")) budget = 0;
        else if (decimal(value, value + strlen(value), IZ_EXEFS_MAX_MIB, &mib) && mib >= IZ_EXEFS_MIN_MIB)
            budget = mib;
    }
    fclose(file);
    return budget;
}

unsigned iz_game_exefs_budget(const char *self, uint64_t title) {
    return read_exefs_budget(open_game_config(self, title, false), iz_default_game_settings(title, false).exefs_budget);
}

static unsigned read_reported(FILE *file) {
    unsigned result = 0;
    if (!file) return result;
    char line[CONFIG_LINE];
    for (const char *value; (value = next_value(file, "reported_mib", line));) {
        unsigned mib;
        if (!strcmp(value, "auto")) result = 0;
        else if (decimal(value, value + strlen(value), IZ_REPORTED_MAX_MIB, &mib) && mib >= IZ_REPORTED_MIN_MIB)
            result = mib;
    }
    return result;
}

unsigned iz_step_reported_mib(unsigned current, int delta) {
    if (!delta) return current;
    if (!current) return delta > 0 ? IZ_REPORTED_MIN_MIB : 0;
    if (delta < 0 && current <= IZ_REPORTED_MIN_MIB) return 0;
    int next = (int)current + delta;
    if (next < IZ_REPORTED_MIN_MIB) return IZ_REPORTED_MIN_MIB;
    if (next > IZ_REPORTED_MAX_MIB) return IZ_REPORTED_MAX_MIB;
    return (unsigned)next;
}

static bool valid_learning(const IzLearnedMemory *memory) {
    return (!memory->next || memory->next == 8992 || memory->next == 9600) &&
        (!memory->blocked || memory->blocked == 8992 || memory->blocked == 9600) &&
        memory->good_mask <= 3 && (!memory->blocked || memory->next < memory->blocked);
}

static IzLearnedMemory read_learning(FILE *file) {
    IzLearnedMemory state = {0};
    if (!file) return state;
    char line[CONFIG_LINE];
    for (const char *v; (v = next_value(file, "direct_learning", line));) {
        if (!strcmp(v, "off")) { state = (IzLearnedMemory){0}; continue; }
        IzLearnedMemory candidate = {.enabled = true};
        unsigned *fields[] = {&candidate.next, &candidate.good_mask, &candidate.blocked};
        if (strncmp(v, "on ", 3)) continue;
        v += 3;
        for (unsigned i = 0; i < 3; ++i) {
            const char *end = i == 2 ? v + strlen(v) : strchr(v, ' ');
            if (!end || !decimal(v, end, IZ_REPORTED_MAX_MIB, fields[i])) break;
            if (i == 2) {
                if (valid_learning(&candidate)) state = candidate;
                break;
            }
            v = end + 1;
        }
    }
    return state;
}

static bool read_direct_policy(FILE *file, unsigned *manual, IzLearnedMemory *learned) {
    if (!file) return false;
    const unsigned selected = read_reported(file);
    if (ferror(file) || fseek(file, 0, SEEK_SET)) return false;
    const IzLearnedMemory state = read_learning(file);
    if (ferror(file)) return false;
    *manual = selected;
    *learned = state;
    return true;
}

bool iz_direct_memory_settings(const char *self, uint64_t title, unsigned *manual, IzLearnedMemory *learned) {
    FILE *file = open_game_config(self, title, false);
    const bool read = read_direct_policy(file, manual, learned);
    const bool closed = file && !fclose(file);
    if (!read || !closed) {
        *manual = 0;
        *learned = (IzLearnedMemory){0};
        return false;
    }
    return true;
}

unsigned iz_game_reported_mib(const char *self, uint64_t title) {
    unsigned manual;
    IzLearnedMemory state;
    iz_direct_memory_settings(self, title, &manual, &state);
    return manual;
}

IzLearnedMemory iz_game_learned_memory(const char *self, uint64_t title) {
    unsigned manual;
    IzLearnedMemory state;
    iz_direct_memory_settings(self, title, &manual, &state);
    return state;
}

static bool read_game_toggle(FILE *file, const char *key, bool enabled) {
    if (!file) return enabled;
    char line[CONFIG_LINE];
    for (const char *value; (value = next_value(file, key, line));) {
        if (!strcmp(value, "off")) enabled = false;
        else if (!strcmp(value, "on")) enabled = true;
    }
    fclose(file);
    return enabled;
}

bool iz_game_dlc(const char *self, uint64_t title) {
    return read_game_toggle(open_game_config(self, title, false), "dlc", default_game_settings.dlc_enabled);
}

bool iz_game_native_nvn(const char *self, uint64_t title) {
    return read_game_toggle(open_game_config(self, title, false), "nvnnative", default_game_settings.native_nvn);
}

/* The tag is returned by AM and SET. NS uses the separate NACP language index. */
static const struct {
    const char *tag;
    const char *label;
    int application_index;
} game_languages[IZ_LANGUAGE_COUNT] = {
    [IZ_LANGUAGE_SYSTEM] = {"system", "System", -1},
    [IZ_LANGUAGE_JAPANESE] = {"ja", "Japanese", 2},
    [IZ_LANGUAGE_ENGLISH_US] = {"en-US", "English (US)", 0},
    [IZ_LANGUAGE_ENGLISH_UK] = {"en-GB", "English (UK)", 1},
    [IZ_LANGUAGE_FRENCH] = {"fr", "French", 3},
    [IZ_LANGUAGE_FRENCH_CA] = {"fr-CA", "French (Canada)", 9},
    [IZ_LANGUAGE_GERMAN] = {"de", "German", 4},
    [IZ_LANGUAGE_ITALIAN] = {"it", "Italian", 7},
    [IZ_LANGUAGE_SPANISH] = {"es", "Spanish (Spain)", 6},
    [IZ_LANGUAGE_SPANISH_LATAM] = {"es-419", "Spanish (Latin America)", 5},
    [IZ_LANGUAGE_DUTCH] = {"nl", "Dutch", 8},
    [IZ_LANGUAGE_PORTUGUESE] = {"pt", "Portuguese (Portugal)", 10},
    [IZ_LANGUAGE_PORTUGUESE_BR] = {"pt-BR", "Portuguese (Brazil)", 15},
    [IZ_LANGUAGE_RUSSIAN] = {"ru", "Russian", 11},
    [IZ_LANGUAGE_KOREAN] = {"ko", "Korean", 12},
    [IZ_LANGUAGE_CHINESE_SIMPLIFIED] = {"zh-Hans", "Chinese (Simplified)", 14},
    [IZ_LANGUAGE_CHINESE_TRADITIONAL] = {"zh-Hant", "Chinese (Traditional)", 13},
    [IZ_LANGUAGE_POLISH] = {"pl", "Polish", 16},
    [IZ_LANGUAGE_THAI] = {"th", "Thai", 17},
    [IZ_LANGUAGE_DEFAULT] = {"default", "Global default", -1},
};

static IzGameLanguage read_language(FILE *file, IzGameLanguage selected, unsigned count) {
    if (!file) return selected;
    char line[CONFIG_LINE];
    for (const char *value; (value = next_value(file, "language", line));) {
        for (unsigned i = 0; i < count; ++i)
            if (!strcmp(value, game_languages[i].tag)) { selected = (IzGameLanguage)i; break; }
    }
    fclose(file);
    return selected;
}

static IzGameLanguage resolve_language(const char *self, uint64_t title, bool switch1) {
    const IzGameLanguage selection = read_language(open_game_config(self, title, switch1),
                                                   IZ_LANGUAGE_DEFAULT, IZ_LANGUAGE_COUNT);
    return selection == IZ_LANGUAGE_DEFAULT ? iz_load_library_settings().language : selection;
}

IzGameLanguage iz_game_language(const char *self, uint64_t title) {
    return resolve_language(self, title, false);
}

IzGameLanguage iz_switch1_game_language(const char *self, uint64_t title) {
    return resolve_language(self, title, true);
}

IzGameSettings iz_default_game_settings(uint64_t title, bool switch1) {
    IzGameSettings settings = default_game_settings;
    const uint64_t base = title & ~UINT64_C(0xfff);
    if (!switch1 && base == IZ_SPORTS_RESORT_TITLE_ID)
        settings.exefs_budget = 184;
    if (switch1 && base == UINT64_C(0x0100cd801ce5e000)) settings.room = 544;
    return settings;
}

IzGameSettings iz_load_game_settings(const char *self, uint64_t title, bool switch1) {
    IzGameSettings settings = iz_default_game_settings(title, switch1);
    settings.room = read_number(open_game_config(self, title, switch1), "room",
                                IZ_ROOM_DEFAULT_MIB, IZ_ROOM_MAX_MIB, settings.room);
    settings.exefs_budget = read_exefs_budget(open_game_config(self, title, switch1), settings.exefs_budget);
    settings.language = read_language(open_game_config(self, title, switch1), settings.language, IZ_LANGUAGE_COUNT);
    settings.native_nvn = read_game_toggle(open_game_config(self, title, switch1), "nvnnative", settings.native_nvn);
    if (!switch1) {
        settings.dlc_enabled = iz_game_dlc(self, title);
        iz_direct_memory_settings(self, title, &settings.reported_mib, &settings.learned);
    }
    return settings;
}

unsigned iz_room_for_exefs(unsigned room, unsigned budget) {
    const unsigned minimum = budget + IZ_ROOM_OVERHEAD_MIB;
    return room < minimum ? minimum : room;
}

// A user or transfer can replace the active file while the watcher is preparing its update.
// Compare the actual backup to the copied prefix, including its exact length, before committing.
static bool still_current_learning(const char *previous, const char *temporary, uint64_t copied, const IzLearnedMemory *expected) {
    FILE *source = fopen(previous, "rb");
    FILE *snapshot = fopen(temporary, "rb");
    unsigned manual;
    IzLearnedMemory state;
    bool ok = snapshot && read_direct_policy(source, &manual, &state) && !manual && state.enabled == expected->enabled &&
              state.next == expected->next && state.good_mask == expected->good_mask && state.blocked == expected->blocked &&
              !fseek(source, 0, SEEK_SET);
    unsigned char a[512], b[sizeof a];
    while (ok && copied) {
        const size_t n = copied < sizeof a ? (size_t)copied : sizeof a;
        ok = fread(a, 1, n, source) == n && fread(b, 1, n, snapshot) == n && !memcmp(a, b, n);
        copied -= n;
    }
    if (ok) ok = fgetc(source) == EOF && !ferror(source);
    if (source && fclose(source)) ok = false;
    if (snapshot && fclose(snapshot)) ok = false;
    return ok;
}

static bool finish_config(const char *path, const char *previous, const char *temporary, bool active, bool ok,
                          uint64_t copied, const IzLearnedMemory *expected) {
    // FAT does not replace on rename. Readers use the backup between renames.
    bool moved = false;
    if (ok && active) {
        moved = (!unlink(previous) || errno == ENOENT) && !rename(path, previous);
        ok = moved;
    }
    if (ok && expected) ok = still_current_learning(previous, temporary, copied, expected);
    struct stat status;
    if (ok && expected) ok = lstat(path, &status) && errno == ENOENT;
    if (ok) ok = !rename(temporary, path);
    if (!ok && moved && lstat(path, &status) && errno == ENOENT) rename(previous, path);
    unlink(ok ? previous : temporary);
    return ok;
}

bool iz_finish_config(const char *path, const char *previous, const char *temporary, bool active, bool ok) {
    return finish_config(path, previous, temporary, active, ok, 0, NULL);
}

static bool write_game_config(const char *self, uint64_t title, bool switch1, const IzGameSettings *settings,
                              const IzLearnedMemory *expected, const IzLearnedMemory *learned) {
    char folder[704], path[736], previous[736], temporary[736];
    if (!iz_app_data_prepare(self)) return false;
#ifdef IZ_HAS_SWITCH1
    if (switch1) {
        if (!iz_switch1_data_path(self, title, folder, sizeof folder)) return false;
    } else
#endif
    if (!config_data_path(self, title, switch1, folder, sizeof folder)) return false;
    struct stat status;
    if (mkdir(folder, 0777) && (errno != EEXIST || stat(folder, &status) || !S_ISDIR(status.st_mode))) return false;
    snprintf(path, sizeof(path), "%s/loader.cfg", folder);
    snprintf(previous, sizeof(previous), "%s/loader.cfg.previous", folder);
    snprintf(temporary, sizeof(temporary), "%s/loader.cfg.tmp", folder);
    FILE *existing = fopen(path, "rb");
    const bool active = existing != NULL;
    if (!existing) {
        if (errno != ENOENT) return false;
        existing = fopen(previous, "rb");
        if (!existing && errno != ENOENT) return false;
    }

    if (expected && !existing) return false;
    uint64_t copied = 0;
    FILE *file = fopen(temporary, "wb");
    bool ok = file != NULL;
    if (existing) {
        unsigned char chunk[512];
        size_t length;
        while (ok && (length = fread(chunk, 1, sizeof(chunk), existing))) {
            ok = fwrite(chunk, 1, length, file) == length;
            copied += length;
        }
        if (ferror(existing)) ok = false;
        if (fclose(existing)) ok = false;
    }
    if (file) {
        if (ok && !switch1) {
            if (learned->enabled)
                ok = fprintf(file, "\ndirect_learning=on %u %u %u\n", learned->next, learned->good_mask, learned->blocked) > 0;
            else ok = fputs("\ndirect_learning=off\n", file) >= 0;
        }
        if (ok && settings) {
            if (!switch1) {
                if (settings->reported_mib) ok = fprintf(file, "\nreported_mib=%u\n", settings->reported_mib) > 0;
                else ok = fputs("\nreported_mib=auto\n", file) >= 0;
            }
            char exefs[sizeof("4294967295")] = "auto";
            if (settings->exefs_budget) snprintf(exefs, sizeof(exefs), "%u", settings->exefs_budget);
            if (ok) ok = fprintf(file, "\nroom=%u\nexefs=%s\nlanguage=%s\nnvnnative=%s\ndlc=%s\n", settings->room, exefs,
                                 game_languages[settings->language].tag, settings->native_nvn ? "on" : "off",
                                 settings->dlc_enabled ? "on" : "off") >= 0;
        }
        if (ok) ok = !fflush(file) && !fsync(fileno(file));
        if (fclose(file)) ok = false;
    }
    return finish_config(path, previous, temporary, active, ok, copied, expected);
}

// The menu and the loader watcher share the same FAT rename transaction and temporary name.
static atomic_flag game_config_busy = ATOMIC_FLAG_INIT;

bool iz_update_game_learning(const char *self, uint64_t title, const IzLearnedMemory *expected, const IzLearnedMemory *next) {
    if (!expected->enabled || !next->enabled || !valid_learning(next) || atomic_flag_test_and_set(&game_config_busy)) return false;
    const bool ok = write_game_config(self, title, false, NULL, expected, next);
    atomic_flag_clear(&game_config_busy);
    return ok;
}

bool iz_save_game_settings(const char *self, uint64_t title, bool switch1, const IzGameSettings *settings) {
    const unsigned room = settings->room, budget = settings->exefs_budget;
    if (!valid_learning(&settings->learned) || (switch1 && settings->learned.enabled)) return false;
    if (settings->reported_mib && (switch1 || settings->reported_mib < IZ_REPORTED_MIN_MIB ||
        settings->reported_mib > IZ_REPORTED_MAX_MIB)) return false;
    if (room < IZ_ROOM_DEFAULT_MIB || room > IZ_ROOM_MAX_MIB ||
        (budget && (budget < IZ_EXEFS_MIN_MIB || budget > room - IZ_ROOM_OVERHEAD_MIB)) ||
        (unsigned)settings->language >= IZ_LANGUAGE_COUNT) return false;

    if (atomic_flag_test_and_set(&game_config_busy)) return false;
    const bool ok = write_game_config(self, title, switch1, settings, NULL, &settings->learned);
    atomic_flag_clear(&game_config_busy);
    return ok;
}

static FILE *open_library_in(const char *root) {
    char path[768];
    snprintf(path, sizeof path, "%s/library.cfg", root);
    FILE *file = fopen(path, "r");
    if (file || errno != ENOENT) return file;
    snprintf(path, sizeof path, "%s/library.cfg.previous", root);
    return fopen(path, "r");
}

static FILE *open_library_settings(void) {
    const char *root = iz_install_root();
    FILE *file = open_library_in(root);
    if (file || errno != ENOENT) return file;
    file = open_library_in(!strcmp(root, IZ2S_APP_ROOT) ? KAIHEN_APP_ROOT : IZ2S_APP_ROOT);
    if (file || errno != ENOENT) return file;
    // Earlier builds kept this shared file. Read it until the selected profile
    // has its own settings; never remove or rewrite the old installation's copy.
    return open_library_in(IZ_SHARED_DATA);
}

bool iz_layered_progress_screens(void) {
    return read_game_toggle(open_library_settings(), "progress_screens", true);
}

IzLibrarySettings iz_load_library_settings(void) {
    return (IzLibrarySettings){
        .language = read_language(open_library_settings(), IZ_LANGUAGE_SYSTEM, IZ_LANGUAGE_DEFAULT),
        .save_slot = read_number(open_library_settings(), "save_slot", 1, 9, 1),
        .auto_clean = read_game_toggle(open_library_settings(), "auto_clean", true),
        .progress_screens = iz_layered_progress_screens(),
    };
}

bool iz_save_library_settings(const IzLibrarySettings *settings) {
    if ((unsigned)settings->language >= IZ_LANGUAGE_DEFAULT || settings->save_slot < 1 || settings->save_slot > 9)
        return false;
    char path[768], previous[800], temporary[800];
    if (!iz_app_data_prepare(NULL) || !iz_app_data_path(NULL, "library.cfg", path, sizeof path)) return false;
    snprintf(previous, sizeof previous, "%s.previous", path);
    snprintf(temporary, sizeof temporary, "%s.tmp", path);
    struct stat st;
    const bool active = stat(path, &st) == 0;
    if (active ? !S_ISREG(st.st_mode) : errno != ENOENT) return false;
    FILE *file = fopen(temporary, "w");
    if (!file) return false;
    bool ok = fprintf(file, "language=%s\nsave_slot=%u\nauto_clean=%s\nprogress_screens=%s\n",
                      game_languages[settings->language].tag, settings->save_slot,
                      settings->auto_clean ? "on" : "off", settings->progress_screens ? "on" : "off") > 0 && !fflush(file) && !fsync(fileno(file));
    if (fclose(file)) ok = false;
    return iz_finish_config(path, previous, temporary, active, ok);
}

const char *iz_game_language_label(IzGameLanguage language) {
    if ((unsigned)language >= IZ_LANGUAGE_COUNT) language = IZ_LANGUAGE_SYSTEM;
    return game_languages[language].label;
}

uint64_t iz_game_language_code(IzGameLanguage language) {
    if (language == IZ_LANGUAGE_SYSTEM || (unsigned)language >= IZ_LANGUAGE_DEFAULT) return 0;
    const unsigned char *tag = (const unsigned char *)game_languages[language].tag;
    uint64_t code = 0;
    for (unsigned i = 0; tag[i]; ++i) code |= (uint64_t)tag[i] << (i * 8);
    return code;
}

int iz_game_application_language(IzGameLanguage language) {
    return (unsigned)language < IZ_LANGUAGE_COUNT ? game_languages[language].application_index : -1;
}

unsigned iz_transfer_split(const char *self) {
    char path[704];
    if (!iz_app_data_path(self, "menu.cfg", path, sizeof(path))) return 0;
    FILE *file = fopen(path, "r");
    if (!file && errno == ENOENT && iz_sibling_path(self, "menu.cfg", path, sizeof path)) file = fopen(path, "r");
    return read_number(file, "split", 0, IZ_SPLIT_MAX_MIB, 0);
}

unsigned iz_room_from_args(const char *args) {
    if (!args) return IZ_ROOM_DEFAULT_MIB;
    unsigned result = IZ_ROOM_DEFAULT_MIB;
    bool game = false;
    while (*args) {
        while (*args == ' ' || *args == '\t') ++args;
        const bool quoted = *args == '"';
        if (quoted) ++args;
        const char *end = args;
        while (*end && (quoted ? *end != '"' : *end != ' ' && *end != '\t')) ++end;
        const size_t length = (size_t)(end - args);
        if (length > 6 && !memcmp(args, "--nup=", 6)) game = true;
        if (length > 5 && !memcmp(args, "room=", 5)) {
            unsigned value;
            if (decimal(args + 5, end, IZ_ROOM_MAX_MIB, &value) && value >= IZ_ROOM_DEFAULT_MIB)
                result = value;
        }
        args = end + (quoted && *end == '"');
    }
    return game ? result : IZ_ROOM_DEFAULT_MIB;
}
