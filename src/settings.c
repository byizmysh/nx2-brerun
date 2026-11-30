#include "settings.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    if (iz_sibling_path(self, "prod.keys", out, capacity) && readable_key_file(out)) return true;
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
    char folder[sizeof("nup-0000000000000000")];
    title &= ~UINT64_C(0xfff);
    if (!title) return false;
    snprintf(folder, sizeof(folder), "nup-%016llx", (unsigned long long)title);
    return iz_sibling_path(self, folder, out, capacity);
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
        (strcmp(leaf, IZ_SAVE_SUFFIX) && !(layered && (!strcmp(leaf, "/save-lfs") ||
          (!strncmp(leaf, "/save-lfs-", 10) && leaf[10] >= '1' && leaf[10] <= '9' && !leaf[11])))) ||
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
    if (!switch1) settings.dlc_enabled = iz_game_dlc(self, title);
    return settings;
}

unsigned iz_room_for_exefs(unsigned room, unsigned budget) {
    const unsigned minimum = budget + IZ_ROOM_OVERHEAD_MIB;
    return room < minimum ? minimum : room;
}

static bool finish_config(const char *path, const char *previous, const char *temporary, bool active, bool ok) {
    /* FAT does not replace the destination on rename. Readers can recover the old file between renames. */
    if (ok && active) ok = (!unlink(previous) || errno == ENOENT) && !rename(path, previous);
    if (ok && rename(temporary, path)) {
        if (active) rename(previous, path);
        ok = false;
    }
    unlink(ok ? previous : temporary);
    return ok;
}

bool iz_save_game_settings(const char *self, uint64_t title, bool switch1, const IzGameSettings *settings) {
    const unsigned room = settings->room, budget = settings->exefs_budget;
    if (room < IZ_ROOM_DEFAULT_MIB || room > IZ_ROOM_MAX_MIB ||
        (budget && (budget < IZ_EXEFS_MIN_MIB || budget > room - IZ_ROOM_OVERHEAD_MIB)) ||
        (unsigned)settings->language >= IZ_LANGUAGE_COUNT) return false;

    char folder[704], path[736], previous[736], temporary[736];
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

    FILE *file = fopen(temporary, "wb");
    bool ok = file != NULL;
    if (existing) {
        unsigned char chunk[512];
        size_t length;
        while (ok && (length = fread(chunk, 1, sizeof(chunk), existing)))
            ok = fwrite(chunk, 1, length, file) == length;
        if (ferror(existing)) ok = false;
        if (fclose(existing)) ok = false;
    }
    if (file) {
        char exefs[sizeof("4294967295")] = "auto";
        if (budget) snprintf(exefs, sizeof(exefs), "%u", budget);
        if (ok) ok = fprintf(file, "\nroom=%u\nexefs=%s\nlanguage=%s\nnvnnative=%s\ndlc=%s\n", room, exefs,
                             game_languages[settings->language].tag, settings->native_nvn ? "on" : "off",
                             settings->dlc_enabled ? "on" : "off") >= 0 && !fflush(file) && !fsync(fileno(file));
        if (fclose(file)) ok = false;
    }
    return finish_config(path, previous, temporary, active, ok);
}

#define LIBRARY_SETTINGS "sdmc:/nx2-brerun/library.cfg"

static FILE *open_library_settings(void) {
    FILE *file = fopen(LIBRARY_SETTINGS, "r");
    return file || errno != ENOENT ? file : fopen(LIBRARY_SETTINGS ".previous", "r");
}

IzLibrarySettings iz_load_library_settings(void) {
    return (IzLibrarySettings){
        .language = read_language(open_library_settings(), IZ_LANGUAGE_SYSTEM, IZ_LANGUAGE_DEFAULT),
        .save_slot = read_number(open_library_settings(), "save_slot", 1, 9, 1),
        .auto_clean = read_game_toggle(open_library_settings(), "auto_clean", true),
    };
}

bool iz_save_library_settings(const IzLibrarySettings *settings) {
    if ((unsigned)settings->language >= IZ_LANGUAGE_DEFAULT || settings->save_slot < 1 || settings->save_slot > 9)
        return false;
    if (mkdir("sdmc:/nx2-brerun", 0777) && errno != EEXIST) return false;
    struct stat st;
    const bool active = stat(LIBRARY_SETTINGS, &st) == 0;
    if (active ? !S_ISREG(st.st_mode) : errno != ENOENT) return false;
    FILE *file = fopen(LIBRARY_SETTINGS ".tmp", "w");
    if (!file) return false;
    bool ok = fprintf(file, "language=%s\nsave_slot=%u\nauto_clean=%s\n",
                      game_languages[settings->language].tag, settings->save_slot,
                      settings->auto_clean ? "on" : "off") > 0 && !fflush(file) && !fsync(fileno(file));
    if (fclose(file)) ok = false;
    return finish_config(LIBRARY_SETTINGS, LIBRARY_SETTINGS ".previous", LIBRARY_SETTINGS ".tmp", active, ok);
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
    if (!iz_sibling_path(self, "menu.cfg", path, sizeof(path))) return 0;
    return read_number(fopen(path, "r"), "split", 0, IZ_SPLIT_MAX_MIB, 0);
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
