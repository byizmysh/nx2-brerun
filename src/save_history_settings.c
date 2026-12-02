#include "save_history.h"
#include "layered/bridge.h"
#include "settings.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Retain unknown settings written by newer launchers. The normal LayeredFS
 * reader also recognizes the previous file if an earlier FAT rename stopped. */
bool iz_save_history_activate(const char *self, const char *root, bool switch1, unsigned slot) {
    if (slot < 1 || slot > 9 || strlen(root) + sizeof "/layered.cfg.slot.tmp" > IZ_HISTORY_PATH) return false;
    char path[IZ_HISTORY_PATH], prev[IZ_HISTORY_PATH], temp[IZ_HISTORY_PATH];
    snprintf(path, sizeof path, "%s/layered.cfg", root);
    snprintf(prev, sizeof prev, "%s/layered.cfg.previous", root);
    snprintf(temp, sizeof temp, "%s/layered.cfg.slot.tmp", root);
    struct stat st;
    bool active = !lstat(path, &st);
    if (!active && errno != ENOENT) return false;
    IzLayeredSettings cfg;
    if (!active && lstat(prev, &st)) {
        if (errno != ENOENT) return false;
        char defaults[IZ_HISTORY_PATH];
        if (!iz_app_data_path(self, ".launch", defaults, sizeof defaults)) return false;
        iz_layered_settings_read(defaults, &cfg);
        cfg.slot = slot;
        if (switch1) {
            cfg.method = IZ_LAYERED_ENABLED;
            cfg.self = false;
            cfg.mode = IZ_DONOR_AUTO;
            cfg.donor = 0;
        }
        return iz_layered_settings_write(root, &cfg);
    }
    if (!S_ISREG(st.st_mode) || !iz_layered_settings_read(root, &cfg)) return false;
    if (cfg.slot == slot) return true;
    FILE *input = fopen(active ? path : prev, "rb");
    if (!input) return false;
    int fd = open(temp, O_CREAT | O_EXCL | O_WRONLY, 0666);
    if (fd < 0) { fclose(input); return false; }
    FILE *output = fdopen(fd, "wb");
    if (!output) { close(fd); unlink(temp); fclose(input); return false; }
    bool start = true, replaced = false, ok = true;
    char line[256];
    while (ok && fgets(line, sizeof line, input)) {
        size_t n = strlen(line);
        if (!n) { ok = false; break; }
        if (start && !strncmp(line, "slot=", 5)) {
            if (replaced || n < 6 || line[5] != (char)('0' + cfg.slot) ||
                line[6 + strspn(line + 6, "\r\n")]) { ok = false; break; }
            line[5] = (char)('0' + slot);
            replaced = true;
        }
        ok = fwrite(line, 1, n, output) == n;
        start = line[n - 1] == '\n';
    }
    ok = ok && replaced && !ferror(input) && !fflush(output) && !fsync(fileno(output));
    if (fclose(input)) ok = false;
    if (fclose(output)) ok = false;
    return iz_finish_config(path, prev, temp, active, ok);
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

bool iz_save_history_label(const char *path, const char *label) {
    char name[IZ_HISTORY_PATH], prev[IZ_HISTORY_PATH], temp[IZ_HISTORY_PATH];
    struct stat st;
    if (!name_valid(label) || lstat(path, &st) || !S_ISDIR(st.st_mode) ||
        !metadata_path(name, path, ".label") || !metadata_path(prev, path, ".label.previous") ||
        !metadata_path(temp, path, ".label.tmp")) return false;
    bool active = !lstat(name, &st);
    if (active ? !S_ISREG(st.st_mode) : errno != ENOENT) return false;
    int fd = open(temp, O_CREAT | O_EXCL | O_WRONLY, 0666);
    if (fd < 0) return false;
    size_t n = strlen(label);
    bool ok = write(fd, label, n) == (ssize_t)n && !fsync(fd);
    if (close(fd)) ok = false;
    return iz_finish_config(name, prev, temp, active, ok);
}
