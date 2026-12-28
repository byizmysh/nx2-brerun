#include "layered/save_slot.h"
#include "settings.h"
#include "direct_slot_config.h"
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
        if (digit > 9 || digit > max || value > (max - digit) / 10) return false;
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
#include "iz2s_marker.inc"

static int directory_entries(const char *path);

static bool previous_iz2s_data(void) {
    const char *const files[] = {
        IZ2S_APP_ROOT "/library.cfg", IZ2S_APP_ROOT "/library.cfg.previous",
        IZ2S_APP_ROOT "/menu.cfg", IZ2S_APP_ROOT "/.layered-language",
        IZ2S_APP_ROOT "/.launch/layered.cfg", IZ2S_APP_ROOT "/.launch/layered.cfg.previous",
    };
    struct stat st;
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i)
        if (!lstat(files[i], &st) || errno != ENOENT) return true;

    const char *contents = IZ2S_APP_ROOT "/contents";
    if (lstat(contents, &st)) return errno != ENOENT;
    return !S_ISDIR(st.st_mode) || directory_entries(contents) != 0;
}

static bool use_legacy_iz2s_root(void) {
    if (!manifest_has_format("sdmc:/iz2s/iz2sciv-sd-manifest.json", "iz2sciv.sd.v1")) return false;
    const bool shared_menu = manifest_has_format("sdmc:/iz2s/addon/install.json", "iz2s.addon-install.v1") ||
        manifest_has_format("sdmc:/iz2s-setup-manifest.json", "iz2s.stock-sd.v1");
    // The 0.6 menu shares the kaiHEN app directory. Existing data on upgraded
    // cards keeps the original profile, including when both roots have slots.
    return !shared_menu || previous_iz2s_data();
}

const char *iz_install_root(void) {
#ifdef __SWITCH__
    static atomic_int layout = 0;
    int selected = atomic_load(&layout);
    if (!selected) {
        struct stat st;
        // An early call before SD mount must not freeze the default profile.
        if (stat("sdmc:/", &st) || !S_ISDIR(st.st_mode)) return KAIHEN_APP_ROOT;
        const int detected = use_legacy_iz2s_root() ? 2 : 1;
        int empty = 0;
        atomic_compare_exchange_strong(&layout, &empty, detected);
        selected = atomic_load(&layout);
    }
    return selected == 2 ? IZ2S_APP_ROOT : KAIHEN_APP_ROOT;
#else
    // Host filesystem tests switch between independent card layouts in one process.
    return use_legacy_iz2s_root() ? IZ2S_APP_ROOT : KAIHEN_APP_ROOT;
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
    (void)alternate_install;
    struct stat st;
    if (!iz_game_layout_ready(path) || !iz_direct_slots_ready(path)) return -1;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    if (!S_ISDIR(st.st_mode)) return -1;
    int score = 1;
    for (unsigned i = 0; i < 18; ++i) {
        char slot[1024];
        int n = i < 9 ? snprintf(slot, sizeof slot, "%s/saves/direct/slot-%u", path, i + 1) :
                        snprintf(slot, sizeof slot, "%s/saves/slot-%u", path, i - 8);
        if (n < 0 || n >= (int)sizeof slot) return -1;
        if (lstat(slot, &st)) { if (errno == ENOENT) continue; return -1; }
        if (!S_ISDIR(st.st_mode)) return -1;
        const int saved = slot_progress(slot);
        if (saved < 0) return -1;
        if (saved) return 3;
        score = 2;
    }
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
    (void)prefix; (void)suffix; (void)layered_compat;
    out->count = 0;
    out->primary_count = 1;
    for (unsigned r = 0; r < (standard ? 2u : 1u); ++r) {
        char *candidate = out->paths[out->count];
        const char *separator = roots[r][strlen(roots[r]) - 1] == '/' ? "" : "/";
        const int n = snprintf(candidate, sizeof out->paths[0], "%s%scontents/%016llX", roots[r], separator,
                               (unsigned long long)title);
        if (n < 0 || (size_t)n >= sizeof out->paths[0]) return false;
        ++out->count;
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
       Ties prefer the selected installation. Never merge account/save trees. */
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
    const char *installs[] = {local, !strcmp(local, KAIHEN_APP_ROOT) ? IZ2S_APP_ROOT : KAIHEN_APP_ROOT};
    for (size_t i = 0; i < (standard ? 2u : 1u); ++i) {
        char path[IZ_HISTORY_PATH];
        const char *separator = installs[i][strlen(installs[i])-1] == '/' ? "" : "/";
        const int n = snprintf(path, sizeof path, "%s%scontents/%016llX", installs[i], separator,
                               (unsigned long long)(title & ~UINT64_C(0xfff)));
        if (n < 0 || (size_t)n >= sizeof path) return false;
        if (!strcmp(roots[0], path)) continue;
        struct stat st;
        if (lstat(path, &st)) { if (errno == ENOENT) continue; return false; }
        if (!S_ISDIR(st.st_mode) || !iz_game_layout_ready(path) || *count >= IZ_HISTORY_ROOTS) return false;
        strcpy(roots[(*count)++], path);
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
    char data[704];
    unsigned slot = iz_game_direct_slot(self, title);
    return slot && iz_game_data_path(self, title, data, sizeof data) && iz_direct_slots_ready(data) &&
           iz_direct_slot_path(data, slot, out, capacity);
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
        ((!iz_game_slot_number(leaf + 1) || (size_t)(leaf - root) < 13 || memcmp(leaf - 13, "/saves/direct", 13)) &&
         !(layered && iz_layered_slot_number(leaf + 1) && (size_t)(leaf - root) >= 6 && !memcmp(leaf - 6, "/saves", 6))) ||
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

// Keep the same maximum physical line length as the Direct slot reader.
// Never treat the second chunk of a comment as another assignment.
enum { CONFIG_LINE = sizeof(((IzDirectSlotConfig *)0)->line) + 1 };
static bool config_line(FILE *file, char line[CONFIG_LINE], bool *invalid) {
    for (;;) {
        memset(line,1,CONFIG_LINE);
        if (!fgets(line,CONFIG_LINE,file)) return false;
        size_t n=strlen(line);
        bool binary=memchr(line+n+1,0,CONFIG_LINE-n-1)!=NULL;
        bool complete=memchr(line,'\n',CONFIG_LINE)!=NULL;
        if (!binary && (complete || n<CONFIG_LINE-1)) return true;
        if (invalid) *invalid=true;
        if (!complete) {
            int c;
            do { c=fgetc(file); } while (c!=EOF && c!='\n');
        }
    }
}

static const IzGameSettings default_game_settings = {
    .room = IZ_ROOM_DEFAULT_MIB, .language = IZ_LANGUAGE_DEFAULT, .dlc_enabled = true,
};

static char *value_for_key(char *line,const char *key) {
    const size_t key_size = strlen(key);
    char *start=line;
    while (isspace((unsigned char)*start)) ++start;
    if (strncmp(start, key, key_size)) return NULL;
    start += key_size;
    while (isspace((unsigned char)*start)) ++start;
    if (*start++ != '=') return NULL;
    while (isspace((unsigned char)*start)) ++start;
    char *end=strchr(start,'#');
    if (!end) end=start+strlen(start);
    while (end>start && isspace((unsigned char)end[-1])) --end;
    *end=0;
    return start;
}

static char *next_value(FILE *file, const char *key, char line[CONFIG_LINE]) {
    while (config_line(file,line,NULL)) {
        char *value=value_for_key(line,key);
        if (value) return value;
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
    return open_config_folder(folder);
}

#include "switch1/direct_slot.inc"

unsigned iz_game_direct_slot(const char *self, uint64_t title) {
    char folder[704];
    if (!iz_game_data_path(self, title, folder, sizeof folder)) return 0;
    FILE *file = open_config_folder(folder);
    if (!file) return errno == ENOENT ? switch1_direct_slot(self, title, folder, 1, false) : 0;
    IzDirectSlotConfig parser = {.slot = 10};
    char chunk[512]; size_t size;
    while ((size = fread(chunk, 1, sizeof chunk, file))) iz_direct_slot_config_feed(&parser, chunk, size);
    unsigned selected = iz_direct_slot_config_finish(&parser);
    if (ferror(file)) selected = 0;
    if (fclose(file)) selected = 0;
    return switch1_direct_slot(self, title, folder, selected == 10 ? 1 : selected, selected != 10);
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

static unsigned memory_value(const char *value, unsigned result) {
    unsigned mib;
    if (!strcmp(value, "auto")) result = 0;
    else if (decimal(value, value + strlen(value), IZ_REPORTED_MAX_MIB, &mib) && mib >= IZ_REPORTED_MIN_MIB)
        result = mib;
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

static void apply_learning(const char *v, IzLearnedMemory *state) {
    if (!strcmp(v,"off")) { *state=(IzLearnedMemory){0}; return; }
    if (strncmp(v,"on ",3)) return;
    IzLearnedMemory candidate={.enabled=true};
    unsigned *fields[]={&candidate.next,&candidate.good_mask,&candidate.blocked};
    v+=3;
    for (unsigned i=0;i<3;++i) {
        const char *end=i==2 ? v+strlen(v) : strchr(v,' ');
        if (!end || !decimal(v,end,IZ_REPORTED_MAX_MIB,fields[i])) return;
        if (i<2) v=end+1;
    }
    if (valid_learning(&candidate)) *state=candidate;
}

static bool read_direct_policy(FILE *file, unsigned *manual, IzLearnedMemory *learned) {
    if (!file) return false;
    unsigned selected=0;
    IzLearnedMemory state={0};
    char line[CONFIG_LINE];
    bool invalid=false;
    while (config_line(file,line,&invalid)) {
        const char *v;
        if ((v=value_for_key(line,"reported_mib"))) selected=memory_value(v,selected);
        else if ((v=value_for_key(line,"direct_learning"))) apply_learning(v,&state);
    }
    if (invalid) return false;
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

static bool read_game_toggle_checked(FILE *file, const char *key, bool *setting, bool strict) {
    if (!file) return errno == ENOENT;
    bool enabled = *setting, valid = true, damaged = false;
    char line[CONFIG_LINE];
    while (config_line(file, line, &damaged)) {
        const char *value = value_for_key(line, key);
        if (!value) continue;
        valid = true;
        if (!strcmp(value, "off")) enabled = false;
        else if (!strcmp(value, "on")) enabled = true;
        else valid = !strict;
    }
    const bool complete = valid && !damaged && !ferror(file);
    if (fclose(file) || !complete) return false;
    *setting = enabled;
    return true;
}

static bool read_game_toggle(FILE *file, const char *key, bool fallback) {
    read_game_toggle_checked(file, key, &fallback, false);
    return fallback;
}

bool iz_read_game_dlc(const char *self, uint64_t title, bool *enabled) {
    char folder[704];
    bool result = default_game_settings.dlc_enabled;
    *enabled = false;
    if (!iz_game_data_path(self, title, folder, sizeof folder) ||
        !read_game_toggle_checked(open_config_folder(folder), "dlc", &result, true)) return false;
    *enabled = result;
    return true;
}

// A damaged preference must not redirect a game to a different save tree.
// A missing setting in an older installation keeps Direct as the default.
static bool library_launch(bool classic, bool *layered) {
    const IzLibrarySettings config=iz_load_library_settings();
    *layered=classic?config.layered1:config.layered2;
    return !config.route_error;
}

bool iz_read_nup_launch(const char *self, uint64_t title, bool *enabled, bool *custom) {
    char folder[704], line[CONFIG_LINE];
    *enabled=false;
    *custom=false;
    if (!iz_game_data_path(self,title,folder,sizeof folder)) return false;
    FILE *f=open_config_folder(folder);
    if (!f && errno!=ENOENT) return false;
    if (f) {
        bool valid=true, invalid=false;
        while (config_line(f,line,&invalid)) {
            const char *v=value_for_key(line,"layered_launch");
            if (!v) continue;
            *custom=strcmp(v,"default")!=0;
            *enabled=!strcmp(v,"on");
            valid=!*custom || *enabled || !strcmp(v,"off");
        }
        const bool ok=valid && !invalid && !ferror(f);
        if (fclose(f) || !ok) return false;
    }
    return *custom || library_launch(false,enabled);
}

bool iz_read_game_layered_launch(const char *self, uint64_t title, bool *enabled) {
    bool custom;
    return iz_read_nup_launch(self,title,enabled,&custom);
}

bool iz_game_dlc(const char *self, uint64_t title) {
    bool enabled;
    return iz_read_game_dlc(self, title, &enabled) && enabled;
}

BrPerformance iz_game_performance(const char *self, uint64_t title) {
    BrPerformance result = {0};
    FILE *f = open_game_config(self,title,false);
    if (!f) return result;
    char line[CONFIG_LINE];
    for (char *text; (text=next_value(f,"direct_performance",line));)
        if (!br_decode_performance(text,&result)) result=(BrPerformance){0};
    bool bad=ferror(f);
    if (fclose(f) || bad) return (BrPerformance){0};
    return result;
}

typedef struct { unsigned menu,panel,mode,layout; } OverlayChoice;

// Read overlay preferences together. Resolving a title directory may walk save
// slots, so do not repeat it for each option at the start of a game.
static void apply_overlay(char *line, unsigned max_mode, OverlayChoice *result) {
    const char *v=value_for_key(line,"direct_menu");
    unsigned *choice=&result->menu;
    if (!v) { v=value_for_key(line,"direct_panel"); choice=&result->panel; }
    if (v) {
        if (!strcmp(v,"on")) *choice=IZ_FORCE_ON;
        else if (!strcmp(v,"off")) *choice=IZ_FORCE_OFF;
        else if (!strcmp(v,"default")) *choice=IZ_INHERIT;
    } else if (max_mode && (v=value_for_key(line,"direct_hud"))) {
        unsigned mode;
        if (decimal(v,v+strlen(v),max_mode,&mode)) result->mode=mode;
    } else if ((v=value_for_key(line,"direct_layout"))) {
        unsigned layout;
        if (decimal(v,v+strlen(v),2,&layout) && layout) result->layout=layout;
    }
}

static OverlayChoice overlay_choice(FILE *file,unsigned max_mode) {
    OverlayChoice result={0};
    if (!file) return result;
    char line[CONFIG_LINE];
    while (config_line(file,line,NULL)) {
        apply_overlay(line,max_mode,&result);
    }
    const bool failed=ferror(file);
    return fclose(file) || failed ? (OverlayChoice){0} : result;
}

static OverlayChoice game_overlay(const char *self,uint64_t title) {
    return overlay_choice(open_game_config(self,title,false),(title>>56)==1?5:4);
}

unsigned iz_game_hud(const char *self,uint64_t title) {
    return game_overlay(self,title).mode;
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
    settings.direct_slot = 1;
    const uint64_t base = title & ~UINT64_C(0xfff);
    if (!switch1 && base == IZ_SPORTS_RESORT_TITLE_ID)
        settings.exefs_budget = 184;
    if (switch1 && base == UINT64_C(0x0100cd801ce5e000)) settings.room = 544;
    return settings;
}

// Resolve the title root once per menu visit. A second lookup can walk every
// numbered slot again or select a different root if the card changes mid-read.
bool iz_game_settings_snapshot(const char *self, uint64_t title, bool switch1,
                               char *folder, size_t cap, IzGameSettings *out) {
    IzGameSettings settings=iz_default_game_settings(title,switch1);
    if (!config_data_path(self,title,switch1,folder,cap)) return false;
    FILE *file=open_config_folder(folder);
    if (!file && errno!=ENOENT) return false;
    OverlayChoice overlay={0};
    IzDirectSlotConfig slot={.slot=10};
    if (file) {
        char line[CONFIG_LINE];
        bool invalid=false, dlc_valid=true;
        while (config_line(file,line,&invalid)) {
            iz_direct_slot_config_feed(&slot,line,strlen(line));
            const char *v;
            unsigned n;
            if ((v=value_for_key(line,"room"))) {
                if (decimal(v,v+strlen(v),IZ_ROOM_MAX_MIB,&n) && n>=IZ_ROOM_DEFAULT_MIB) settings.room=n;
            } else if ((v=value_for_key(line,"exefs"))) {
                if (!strcmp(v,"auto")) settings.exefs_budget=0;
                else if (decimal(v,v+strlen(v),IZ_EXEFS_MAX_MIB,&n) && n>=IZ_EXEFS_MIN_MIB) settings.exefs_budget=n;
            } else if ((v=value_for_key(line,"language"))) {
                for (unsigned i=0;i<IZ_LANGUAGE_COUNT;++i)
                    if (!strcmp(v,game_languages[i].tag)) { settings.language=(IzGameLanguage)i; break; }
            } else if ((v=value_for_key(line,"direct_performance"))) {
                if (!br_decode_performance(v,&settings.performance)) settings.performance=(BrPerformance){0};
            } else if ((v=value_for_key(line,"dlc"))) {
                settings.dlc_enabled=!strcmp(v,"on");
                dlc_valid=settings.dlc_enabled || !strcmp(v,"off");
            } else if ((v=value_for_key(line,"nvnnative"))) {
                if (!strcmp(v,"on")) settings.native_nvn=true;
                else if (!strcmp(v,"off")) settings.native_nvn=false;
            } else if (!switch1 && (v=value_for_key(line,"reported_mib"))) {
                settings.reported_mib=memory_value(v,settings.reported_mib);
            } else if (!switch1 && (v=value_for_key(line,"direct_learning"))) {
                apply_learning(v,&settings.learned);
            } else apply_overlay(line,(title>>56)==1?5:4,&overlay);
        }
        bool failed=invalid || !dlc_valid || ferror(file);
        if (fclose(file) || failed) return false;
    }
    unsigned selected=iz_direct_slot_config_finish(&slot);
    if (!selected) return false;
    settings.direct_slot=switch1_direct_slot(self,title,folder,selected==10?1:selected,selected!=10);
    settings.hud=overlay.mode;
    settings.menu_override=overlay.menu;
    settings.hud_override=overlay.panel;
    *out=settings;
    return true;
}

IzGameSettings iz_load_game_settings(const char *self,uint64_t title,bool switch1) {
    char folder[704];
    IzGameSettings result;
    if (!iz_game_settings_snapshot(self,title,switch1,folder,sizeof folder,&result)) {
        result=iz_default_game_settings(title,switch1);
        result.direct_slot=0;
    }
    return result;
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
                          uint64_t copied, const IzLearnedMemory *expected, bool keep_backup) {
    // FAT does not replace on rename. Readers use the backup between renames.
    bool moved = false;
    if (ok && active) {
        moved = (!unlink(previous) || errno == ENOENT) && !rename(path, previous);
        ok = moved;
    }
    if (ok && expected) ok = still_current_learning(previous, temporary, copied, expected);
    struct stat status;
    if (ok && (expected || keep_backup)) ok = lstat(path, &status) && errno == ENOENT;
    if (ok) ok = !rename(temporary, path);
    if (!ok && moved && lstat(path, &status) && errno == ENOENT) rename(previous, path);
    if (!ok) unlink(temporary);
    else if (!keep_backup) unlink(previous);
    return ok;
}

bool iz_finish_config(const char *path, const char *previous, const char *temporary, bool active, bool ok) {
    return finish_config(path, previous, temporary, active, ok, 0, NULL, false);
}

bool iz_finish_config_retained(const char *path, const char *previous, const char *temporary, bool active, bool ok) {
    return finish_config(path, previous, temporary, active, ok, 0, NULL, true);
}

typedef struct { const BrPerformance *performance; unsigned hud, layout; } DirectTuning;
static bool write_game_config(const char *self, uint64_t title, bool switch1, const IzGameSettings *settings,
                              const IzLearnedMemory *expected, const IzLearnedMemory *learned, unsigned direct_slot, const bool *dlc, const char *layered, const DirectTuning *tuning) {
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
    if (!iz_game_layout_prepare(folder)) return false;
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
        // Validate during the existing copy, including lines split across reads.
        // Never rotate a damaged file over its last usable backup.
        IzDirectSlotConfig scan = {0};
        while (ok && (length = fread(chunk, 1, sizeof(chunk), existing))) {
            iz_direct_slot_config_feed(&scan, (const char *)chunk, length);
            ok = !scan.damaged && fwrite(chunk, 1, length, file) == length;
            copied += length;
        }
        if (ferror(existing)) ok = false;
        if (fclose(existing)) ok = false;
    }
    if (file) {
        if (ok && layered) ok = fprintf(file, "\nlayered_launch=%s\n", layered) > 0;
        if (ok && dlc) ok = fprintf(file, "\ndlc=%s\n", *dlc ? "on" : "off") > 0;
        if (ok && direct_slot) ok = fprintf(file, "\ndirect_slot=%u\n", direct_slot) > 0;
        if (ok && !switch1 && learned) {
            if (learned->enabled)
                ok = fprintf(file, "\ndirect_learning=on %u %u %u\n", learned->next, learned->good_mask, learned->blocked) > 0;
            else ok = fputs("\ndirect_learning=off\n", file) >= 0;
        }
        if (ok && tuning && tuning->layout) {
            ok = fprintf(file,"\ndirect_layout=%u\n",tuning->layout)>0;
            if (ok && tuning->hud) ok = fprintf(file,"direct_hud=%u\n",tuning->hud)>0;
        }
        if (ok && tuning && tuning->performance) {
            const BrPerformance *perf=tuning->performance;
            ok = fprintf(file,"\ndirect_hud=%u\ndirect_performance=",tuning->hud)>0;
            for (unsigned k=0;ok && k<br_tuning_digits(*perf);++k) ok=fputc('0'+perf->value[k],file)!=EOF;
            if (ok) ok=fputc('\n',file)!=EOF;
        }
        if (ok && settings) {
            if (settings->direct_slot) ok = fprintf(file, "\ndirect_slot=%u\n", settings->direct_slot) > 0;
            static const char *const choices[]={"default","on","off"};
            if (ok) ok = fprintf(file,"\ndirect_menu=%s\ndirect_panel=%s\ndirect_hud=%u\ndirect_performance=",
                                 choices[settings->menu_override],choices[settings->hud_override],settings->hud)>0;
            for (unsigned k=0;ok && k<br_tuning_digits(settings->performance);++k)
                ok = fputc('0'+settings->performance.value[k],file)!=EOF;
            if (ok) ok=fputc('\n',file)!=EOF;
            if (ok && !switch1) {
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
    return finish_config(path, previous, temporary, active, ok, copied, expected, false);
}

// The menu and the loader watcher share the same FAT rename transaction and temporary name.
static atomic_flag game_config_busy = ATOMIC_FLAG_INIT;

bool iz_save_direct_tuning(const char *self,uint64_t title,const BrPerformance *perf,unsigned hud) {
    if (!perf || hud>5 || !br_valid_performance(*perf) || (title>>56)!=1 ||
        atomic_flag_test_and_set(&game_config_busy)) return false;
    bool ok=write_game_config(self,title,false,NULL,NULL,NULL,0,NULL,NULL,&(DirectTuning){perf,hud,0});
    atomic_flag_clear(&game_config_busy);
    return ok;
}

bool iz_update_game_learning(const char *self, uint64_t title, const IzLearnedMemory *expected, const IzLearnedMemory *next) {
    if (!expected->enabled || !next->enabled || !valid_learning(next) || atomic_flag_test_and_set(&game_config_busy)) return false;
    const bool ok = write_game_config(self, title, false, NULL, expected, next, 0, NULL, NULL, NULL);
    atomic_flag_clear(&game_config_busy);
    return ok;
}

bool iz_save_game_settings(const char *self, uint64_t title, bool switch1, const IzGameSettings *settings) {
    const unsigned room = settings->room, budget = settings->exefs_budget;
    if (!br_valid_performance(settings->performance)) return false;
    if (settings->menu_override>IZ_FORCE_OFF || settings->hud_override>IZ_FORCE_OFF) return false;
    if (settings->hud > ((title>>56)==1 ? 5u : 4u) || (!settings->direct_slot && (title >> 56) != 1) || settings->direct_slot > 9) return false;
    if (!valid_learning(&settings->learned) || (switch1 && settings->learned.enabled)) return false;
    if (settings->reported_mib && (switch1 || settings->reported_mib < IZ_REPORTED_MIN_MIB ||
        settings->reported_mib > IZ_REPORTED_MAX_MIB)) return false;
    if (room < IZ_ROOM_DEFAULT_MIB || room > IZ_ROOM_MAX_MIB ||
        (budget && (budget < IZ_EXEFS_MIN_MIB || budget > room - IZ_ROOM_OVERHEAD_MIB)) ||
        (unsigned)settings->language >= IZ_LANGUAGE_COUNT) return false;

    if (atomic_flag_test_and_set(&game_config_busy)) return false;
    const bool ok = write_game_config(self, title, switch1, settings, NULL, &settings->learned, 0, NULL, NULL, NULL);
    atomic_flag_clear(&game_config_busy);
    return ok;
}

bool iz_set_game_dlc(const char *self, uint64_t title, bool enabled) {
    if (atomic_flag_test_and_set(&game_config_busy)) return false;
    const bool ok = write_game_config(self, title, false, NULL, NULL, NULL, 0, &enabled, NULL, NULL);
    atomic_flag_clear(&game_config_busy);
    return ok;
}

static bool write_nup_launch(const char *self, uint64_t title, const char *mode) {
    if (atomic_flag_test_and_set(&game_config_busy)) return false;
    const bool ok = write_game_config(self, title, false, NULL, NULL, NULL, 0, NULL, mode, NULL);
    atomic_flag_clear(&game_config_busy);
    return ok;
}

bool iz_set_game_layered_launch(const char *self, uint64_t title, bool enabled) {
    return write_nup_launch(self,title,enabled?"on":"off");
}

bool iz_reset_nup_launch(const char *self, uint64_t title) {
    bool layered;
    return library_launch(false,&layered) && write_nup_launch(self,title,"default");
}

bool iz_select_direct_slot(const char *self, uint64_t title, unsigned slot) {
    char data[704];
    if (slot < 1 || slot > 9 || !iz_game_data_path(self, title, data, sizeof data) || !iz_direct_slots_ready(data)) return false;
    if (atomic_flag_test_and_set(&game_config_busy)) return false;
    const bool ok = switch1_direct_slot(self, title, data, slot, true) == slot &&
        write_game_config(self, title, false, NULL, NULL, NULL, slot, NULL, NULL, NULL);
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

IzOverlayStartup iz_overlay_startup(const char *self,uint64_t title) {
    const OverlayChoice game=title?game_overlay(self,title):(OverlayChoice){0};
    const IzLibrarySettings global=iz_load_library_settings();
    return (IzOverlayStartup){
        .menu=iz_overlay_enabled(game.menu,global.in_game_menu),
        .panel=iz_overlay_enabled(game.panel,global.show_hud),
        .mode=game.mode?game.mode:3, .keys=global.menu_keys,
        .sidebar=global.remember_overlay && game.layout ? game.layout==1 : global.overlay_sidebar,
        .remember=global.remember_overlay,
    };
}

bool iz_overlay_sidebar(void) {
    return read_game_toggle(open_library_settings(), "overlay_sidebar", true);
}

// One Direct title per process. Publish the choice without SD I/O on the
// input or presentation threads. The existing writer coalesces changes and
// uses the same checked replacement as the rest of the per-game settings.
static struct {
    char self[768];
    uint64_t title;
    unsigned saved;
    atomic_uint pending;
    bool enabled;
} overlay_view;
bool iz_overlay_remember(void) {
    return read_game_toggle(open_library_settings(), "remember_overlay", true);
}
// Keep the layout, visibility and write policy from the same launch snapshot.
// Reopening both settings files here could combine different generations.
bool iz_overlay_start(const char *self, uint64_t title, unsigned mode, IzOverlayStartup start) {
    const bool sidebar=start.sidebar;
    atomic_store(&overlay_view.pending,0);
    overlay_view.enabled=title && self && strlen(self)<sizeof overlay_view.self && start.remember;
    if (overlay_view.enabled) {
        strcpy(overlay_view.self,self);
        overlay_view.title=title;
        overlay_view.saved=(mode<<2)|(sidebar?1u:2u);
    }
    return sidebar;
}
void iz_overlay_request(unsigned mode,int sidebar) {
    if (overlay_view.enabled && mode<=4)
        atomic_store(&overlay_view.pending,(mode<<2)|(sidebar?1u:2u));
}
int iz_overlay_flush(void) {
    if (!atomic_load(&overlay_view.pending) || atomic_flag_test_and_set(&game_config_busy)) return 0;
    unsigned next=atomic_exchange(&overlay_view.pending,0);
    int rc=0;
    if (next && next!=overlay_view.saved) {
        const DirectTuning update={NULL,next>>2,next&3};
        if (write_game_config(overlay_view.self,overlay_view.title,false,NULL,NULL,NULL,0,NULL,NULL,&update)) {
            overlay_view.saved=next;
            rc=1;
        } else rc=-1;
    }
    atomic_flag_clear(&game_config_busy);
    return rc;
}

bool iz_layered_progress_screens(void) {
    return read_game_toggle(open_library_settings(), "progress_screens", true);
}

IzLibrarySettings iz_load_library_settings(void) {
    // Read one snapshot. Opening every option separately is expensive on SD
    // and can mix generations when the settings file is being replaced.
    const IzLibrarySettings defaults={.language=IZ_LANGUAGE_SYSTEM,.save_slot=1,
        .auto_clean=true,.progress_screens=true,.overlay_sidebar=true,
        .remember_overlay=true,.in_game_menu=true,.gallery=true};
    IzLibrarySettings result=defaults;
    FILE *f=open_library_settings();
    if (!f) {
        result.route_error=errno!=ENOENT;
        return result;
    }
    const struct { const char *name; bool *value; bool fallback; } flags[]={
        {"auto_clean",&result.auto_clean,true},{"progress_screens",&result.progress_screens,true},
        {"overlay_sidebar",&result.overlay_sidebar,true},{"remember_overlay",&result.remember_overlay,true},
        {"direct_menu",&result.in_game_menu,true},{"direct_panel",&result.show_hud,false},
        {"iz2s_pin_all",&result.iz2s_all,false},{"gallery",&result.gallery,defaults.gallery},{"focus",&result.focus,false},
        {"usb_hint",&result.usb_hint,false},
    };
    char line[CONFIG_LINE];
    while (config_line(f,line,&result.route_error)) {
        const char *v;
        unsigned n;
        if ((v=value_for_key(line,"save_slot"))) {
            if (decimal(v,v+strlen(v),9,&n) && n) result.save_slot=n;
        } else if ((v=value_for_key(line,"menu_keys"))) {
            if (decimal(v,v+strlen(v),BR_KEYS_COUNT-1,&n)) result.menu_keys=n;
        } else if ((v=value_for_key(line,"language"))) {
            for (unsigned i=0;i<IZ_LANGUAGE_DEFAULT;i++)
                if (!strcmp(v,game_languages[i].tag)) { result.language=(IzGameLanguage)i; break; }
        } else if ((v=value_for_key(line,"pc_link"))) {
            if (strlen(v)<sizeof result.pc_address && !v[strspn(v,"0123456789.:")])
                strcpy(result.pc_address,v);
        } else if ((v=value_for_key(line,"hbmenu_pin_all"))) {
            if (!strcmp(v,"on") || !strcmp(v,"off")) {
                result.hb_all=!strcmp(v,"on");
                result.hb_configured=true;
            }
        } else if ((v=value_for_key(line,"switch1_layered")) || (v=value_for_key(line,"switch2_layered"))) {
            if (strcmp(v,"on") && strcmp(v,"off")) result.route_error=true;
            else if (value_for_key(line,"switch1_layered")) result.layered1=!strcmp(v,"on");
            else result.layered2=!strcmp(v,"on");
        } else for (unsigned i=0;i<sizeof flags/sizeof *flags;i++) {
            if (!(v=value_for_key(line,flags[i].name))) continue;
            if (!strcmp(v,"on")) *flags[i].value=true;
            else if (!strcmp(v,"off")) *flags[i].value=false;
            else if (!strcmp(v,"default")) *flags[i].value=flags[i].fallback;
            break;
        }
    }
    const bool failed=ferror(f);
    if (fclose(f) || failed) { result=defaults; result.route_error=true; }
    result.focus=result.gallery && result.focus;
    return result;
}

bool iz_save_library_settings(const IzLibrarySettings *settings) {
    if (!memchr(settings->pc_address,0,sizeof settings->pc_address) ||
        settings->pc_address[strspn(settings->pc_address,"0123456789.:")]) return false;
    if (settings->route_error || settings->menu_keys >= BR_KEYS_COUNT || (unsigned)settings->language >= IZ_LANGUAGE_DEFAULT || settings->save_slot < 1 || settings->save_slot > 9)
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
    bool ok = fprintf(file, "language=%s\nsave_slot=%u\nauto_clean=%s\nprogress_screens=%s\noverlay_sidebar=%s\nremember_overlay=%s\ndirect_menu=%s\ndirect_panel=%s\nmenu_keys=%u\nswitch1_layered=%s\nswitch2_layered=%s\niz2s_pin_all=%s\nhbmenu_pin_all=%s\ngallery=%s\nfocus=%s\nusb_hint=%s\npc_link=%s\n",
                      game_languages[settings->language].tag, settings->save_slot,
                      settings->auto_clean ? "on" : "off", settings->progress_screens ? "on" : "off",
                      settings->overlay_sidebar ? "on" : "off", settings->remember_overlay ? "on" : "off",
                      settings->in_game_menu ? "on" : "off",settings->show_hud ? "on" : "off",settings->menu_keys,
                      settings->layered1 ? "on" : "off",settings->layered2 ? "on" : "off",
                      settings->iz2s_all ? "on" : "off", settings->hb_all ? "on" : "off", settings->gallery ? "on" : "off",
                      settings->gallery && settings->focus ? "on" : "off",settings->usb_hint ? "on" : "off",
                      settings->pc_address) > 0 && !fflush(file) && !fsync(fileno(file));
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

// The first two NACP indices are US and UK English. The settings enum uses a
// different order. Never guess when the preference or the mask is unknown.
IzGameLanguage iz_supported_language(IzGameLanguage selected, uint64_t system, uint32_t mask) {
    if (!mask || (unsigned)selected >= IZ_LANGUAGE_DEFAULT) return selected;
    IzGameLanguage requested = selected, fallback = IZ_LANGUAGE_SYSTEM;
    int best = 32;
    for (IzGameLanguage lang = IZ_LANGUAGE_JAPANESE; lang < IZ_LANGUAGE_DEFAULT; ++lang) {
        if (selected == IZ_LANGUAGE_SYSTEM && system && iz_game_language_code(lang) == system)
            requested = lang;
        int index = iz_game_application_language(lang);
        if (index >= 0 && index < best && (mask & (UINT32_C(1) << index))) {
            best = index;
            fallback = lang;
        }
    }
    int index = iz_game_application_language(requested);
    if (index < 0 || index >= 32 || (mask & (UINT32_C(1) << index)) || best == 32)
        return selected;
    return fallback;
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
            const bool automatic = length > 9 && !memcmp(args + 5, "auto", 4);
            const bool fitted = length > 8 && !memcmp(args + 5, "fit", 3);
            if (decimal(args + (automatic ? 9 : fitted ? 8 : 5), end, IZ_ROOM_MAX_MIB, &value) &&
                (automatic || fitted ? value >= IZ_ROOM_AUTO_MIN && !(value % IZ_ROOM_STEP) : value >= IZ_ROOM_DEFAULT_MIB))
                result = value;
        }
        args = end + (quoted && *end == '"');
    }
    return game ? result : IZ_ROOM_DEFAULT_MIB;
}
