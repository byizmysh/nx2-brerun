#include "save_history.h"
#include "layered/bridge.h"
#include "layered/modsets.h"
#include "layered/save_slot.h"
#include "settings.h"

#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static atomic_flag metadata_writer = ATOMIC_FLAG_INIT;

bool iz_save_metadata_begin(void) {
    return !atomic_flag_test_and_set(&metadata_writer);
}

void iz_save_metadata_end(void) {
    atomic_flag_clear(&metadata_writer);
}

/* These exact names are reserved for uncommitted writes. If power failed,
 * the reader still uses the active or previous file. Start a fresh write
 * under the launcher lock; never open or follow the old file for writing. */
int iz_save_metadata_create_temp(const char *path) {
    const int flags = O_CREAT | O_EXCL | O_WRONLY;
    int fd = open(path, flags, 0666);
    if (fd >= 0 || errno != EEXIST) return fd;
    struct stat st;
    if (lstat(path, &st) || !S_ISREG(st.st_mode) || unlink(path)) return -1;
    return open(path, flags, 0666);
}

typedef enum { SETTINGS_UNREADABLE, SETTINGS_MISSING, SETTINGS_ACTIVE, SETTINGS_PREVIOUS } HistorySettings;

static HistorySettings read_config(const char *directory, IzLayeredSettings *cfg) {
    static const char *const files[] = {"layered.cfg", "layered.cfg.previous"};
    for (unsigned i = 0; i < sizeof files / sizeof *files; ++i) {
        char path[IZ_HISTORY_PATH];
        int n = snprintf(path, sizeof path, "%s/%s", directory, files[i]);
        if (n < 0 || (size_t)n >= sizeof path) return SETTINGS_UNREADABLE;
        struct stat st;
        if (lstat(path, &st)) {
            if (errno != ENOENT) return SETTINGS_UNREADABLE;
            continue;
        }
        if (!S_ISREG(st.st_mode) || !iz_layered_settings_read(directory, cfg)) return SETTINGS_UNREADABLE;
        return i == 0 ? SETTINGS_ACTIVE : SETTINGS_PREVIOUS;
    }
    iz_layered_settings_read("", cfg);
    return SETTINGS_MISSING;
}

static HistorySettings read_slot_config(const char *self, const char *root, bool switch1, IzLayeredSettings *cfg) {
    const HistorySettings found = read_config(root, cfg);
    if (found != SETTINGS_MISSING) return found;
    char defaults[IZ_HISTORY_PATH];
    if (!iz_app_data_path(self, ".launch", defaults, sizeof defaults) ||
        read_config(defaults, cfg) == SETTINGS_UNREADABLE) return SETTINGS_UNREADABLE;
    cfg->slot = iz_load_library_settings().save_slot;
    if (switch1) {
        cfg->method = IZ_LAYERED_ENABLED;
        cfg->self = false;
        cfg->mode = IZ_DONOR_AUTO;
        cfg->donor = 0;
    }
    return found;
}

static bool resolve_slot_route(const IzLayeredSettings *cfg, const char *root, IzSaveHistoryGame game, bool *own) {
    const uint64_t configured = iz_layered_configured_donor(cfg, game.switch1, game.host);
    *own = iz_layered_donor_is_self(configured, game.title);
    if (!game.route.attempt) return true;
    /* A changed launch context must not turn a requested own-slot edit into a
     * write to the ordinary slot or mod selection. */
    if (!game.route.nonce || !iz_layered_donor_is_self(game.route.title, game.title) ||
        game.route.mode != cfg->mode || strcmp(game.route.data, root) || !cfg->self ||
        cfg->method == IZ_LAYERED_DIRECT || (configured && !*own)) return false;
    *own = true;
    return true;
}

unsigned iz_save_history_active_slot(const char *self, const char *root, IzSaveHistoryGame game) {
    IzLayeredSettings cfg;
    bool own;
    if (read_slot_config(self, root, game.switch1, &cfg) == SETTINGS_UNREADABLE ||
        !resolve_slot_route(&cfg, root, game, &own)) return 0;
    const int bound = iz_modsets_binding(root);
    if (bound < 0) return 0;
    if (own) return cfg.self_slot;
    if (bound) return (unsigned)bound;
    return game.switch1 || cfg.slot_selected ? cfg.slot :
        iz_layered_initial_slot(self, game.title, root, cfg.slot, cfg.self_slot);
}

/* Rewrite only the selected route. Keep the other slot and settings written
 * by newer launchers. The previous file is readable during a FAT rename. */
static bool activate_slot(const char *root, HistorySettings found, IzLayeredSettings cfg, bool own, unsigned slot, bool manual) {
    unsigned *current = own ? &cfg.self_slot : &cfg.slot;
    const bool mark = manual && !cfg.slot_selected;
    if (found == SETTINGS_MISSING) {
        *current = slot;
        if (mark) cfg.slot_selected = true;
        return iz_layered_settings_write(root, &cfg);
    }
    if (*current == slot && !mark) return true;
    if (strlen(root) + sizeof "/layered.cfg.slot.tmp" > IZ_HISTORY_PATH) return false;
    char path[IZ_HISTORY_PATH], prev[IZ_HISTORY_PATH], temp[IZ_HISTORY_PATH];
    snprintf(path, sizeof path, "%s/layered.cfg", root);
    snprintf(prev, sizeof prev, "%s/layered.cfg.previous", root);
    snprintf(temp, sizeof temp, "%s/layered.cfg.slot.tmp", root);
    const bool active = found == SETTINGS_ACTIVE;
    FILE *input = fopen(active ? path : prev, "rb");
    if (!input) return false;
    int fd = iz_save_metadata_create_temp(temp);
    if (fd < 0) { fclose(input); return false; }
    FILE *output = fdopen(fd, "wb");
    if (!output) { close(fd); unlink(temp); fclose(input); return false; }
    bool start = true, replaced = false, ok = true;
    const char *key = own ? "self_slot=" : "slot=";
    const size_t key_length = strlen(key);
    char line[256];
    bool marked = false;
    while (ok && fgets(line, sizeof line, input)) {
        size_t n = strlen(line);
        if (!n) { ok = false; break; }
        if (start && !strncmp(line, key, key_length)) {
            if (replaced || n <= key_length || line[key_length] != (char)('0' + *current) ||
                line[key_length + 1 + strspn(line + key_length + 1, "\r\n")]) { ok = false; break; }
            line[key_length] = (char)('0' + slot);
            replaced = true;
        }
        if (mark && start && !strncmp(line, "slot_selected=", 14)) {
            if (marked || line[14] != '0') { ok = false; break; }
            line[14] = '1';
            marked = true;
        }
        ok = fwrite(line, 1, n, output) == n;
        start = line[n - 1] == '\n';
    }
    if (ok && mark && !marked) ok = fputs(start ? "slot_selected=1\n" : "\nslot_selected=1\n", output) >= 0;
    ok = ok && replaced && !ferror(input) && !fflush(output) && !fsync(fileno(output));
    if (fclose(input)) ok = false;
    if (fclose(output)) ok = false;
    return iz_finish_config(path, prev, temp, active, ok);
}

IzSaveSelection iz_save_history_activate(const char *self, const char *root, IzSaveHistoryGame game, unsigned slot) {
    if (slot < 1 || slot > 9 || !iz_save_metadata_begin()) return IZ_SAVE_SELECTION_FAILED;
    IzLayeredSettings cfg;
    const HistorySettings found = read_slot_config(self, root, game.switch1, &cfg);
    IzSaveSelection selected = IZ_SAVE_SELECTION_FAILED;
    bool own;
    if (found != SETTINGS_UNREADABLE && resolve_slot_route(&cfg, root, game, &own)) {
        if (own) {
            if (iz_modsets_binding(root) >= 0 && activate_slot(root, found, cfg, true, slot, false))
                selected = IZ_SAVE_SELECTION_SELF;
        } else {
            const int bound = iz_modsets_rebind_if_set(root, slot);
            if (bound == 1) selected = IZ_SAVE_SELECTION_PROFILE;
            else if (bound == 0 && activate_slot(root, found, cfg, false, slot,
                     !game.switch1 && (game.title >> 56) == 4)) selected = IZ_SAVE_SELECTION_DONOR;
        }
    }
    iz_save_metadata_end();
    return selected;
}

static bool name_valid(const char *s) {
    if (strlen(s) >= 64) return false;
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p)
        if (*p < 0x20 || *p == 0x7f) return false;
    return true;
}

static bool metadata_path(char out[IZ_HISTORY_PATH], const char *path, const char *suffix) {
    const int n = snprintf(out, IZ_HISTORY_PATH, "%s%s", path, suffix);
    return n > 0 && n < IZ_HISTORY_PATH;
}

void iz_save_history_read_label(const char *path, char out[64]) {
    out[0] = 0;
    char name[IZ_HISTORY_PATH];
    struct stat st;
    if (!metadata_path(name, path, ".label")) return;
    if (lstat(name, &st)) {
        if (errno != ENOENT || !metadata_path(name, path, ".label.previous") || lstat(name, &st)) return;
    }
    if (!S_ISREG(st.st_mode) || st.st_size < 0 || st.st_size >= 64) return;
    FILE *f = fopen(name, "rb");
    if (!f) return;
    char input[65] = {0};
    size_t n = fread(input, 1, 64, f);
    bool ok = !ferror(f) && n == (size_t)st.st_size && strlen(input) == n && name_valid(input);
    if (!fclose(f) && ok) strcpy(out, input);
}

static bool write_label(const char *path, const char *label) {
    char name[IZ_HISTORY_PATH], prev[IZ_HISTORY_PATH], temp[IZ_HISTORY_PATH];
    struct stat st;
    if (!name_valid(label) || lstat(path, &st) || !S_ISDIR(st.st_mode) ||
        !metadata_path(name, path, ".label") || !metadata_path(prev, path, ".label.previous") ||
        !metadata_path(temp, path, ".label.tmp")) return false;
    bool active = !lstat(name, &st);
    if (active ? !S_ISREG(st.st_mode) : errno != ENOENT) return false;
    int fd = iz_save_metadata_create_temp(temp);
    if (fd < 0) return false;
    size_t n = strlen(label);
    bool ok = write(fd, label, n) == (ssize_t)n && !fsync(fd);
    if (close(fd)) ok = false;
    return iz_finish_config(name, prev, temp, active, ok);
}

bool iz_save_history_label(const char *path, const char *label) {
    if (!iz_save_metadata_begin()) return false;
    bool ok = write_label(path, label);
    iz_save_metadata_end();
    return ok;
}
