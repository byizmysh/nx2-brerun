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
