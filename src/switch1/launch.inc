#include "switch1/archive_preview.h"
#ifdef IZ_HAS_SWITCH1
#include "nsz_import.h"
extern bool r129_iz_nsz_cache_ready(const char *, char *, size_t, bool *);
extern void r129_iz_nsz_import(void *);
#endif

bool iz_switch1_source(const char *path) {
#ifndef IZ_HAS_SWITCH1
    (void)path;
    return false;
#else
    static const char root[] = "sdmc:/Games/Switch1/";
    if (strncasecmp(path, root, sizeof(root) - 1) || strpbrk(path + 6, "\\:\t\r\n")) return false;
    const char *part = path + sizeof(root) - 1;
    for (const char *slash; (slash = strchr(part, '/')); part = slash + 1)
        if (slash == part || *part == '.') return false;
    return *part != '.' && iz_archive_first(part) && !iz_library_update_file(part);
#endif
}

bool iz_switch1_import(const char *path, char folder[512], uint64_t *title) {
    *title = 0;
#ifndef IZ_HAS_SWITCH1
    (void)path;
    (void)folder;
    return false;
#else
    if (!iz_switch1_source(path) || !r129_iz_nsz_cache_ready(path, folder, 512, NULL)) return false;
    unsigned char npdm[128];
    const uint64_t base = read_npdm(folder, npdm);
    if (base >> 56 != 1 || !(npdm[0x0c] & 1)) return false;
    *title = base;
    return true;
#endif
}

bool iz_switch1_update_file(const char *source, char path[512], uint64_t *bytes, uint64_t *stamp) {
#ifdef IZ_HAS_SWITCH1
    IzSwitchArchive archive;
    if (!strncmp(source, "sdmc:/", 6) && iz_archive_find_update(source, path) > 0 &&
        iz_archive_open(&archive, path)) {
        *bytes = iz_archive_size(&archive);
        if (stamp) *stamp = archive.stamp;
        return true;
    }
#else
    (void)source;
    (void)bytes;
    (void)stamp;
#endif
    path[0] = 0;
    return false;
}

bool iz_switch1_archive_preview(const char *source, const char *keys, bool cover, IzSwitchArchivePreview *out) {
    *out = (IzSwitchArchivePreview){0};
#ifdef IZ_HAS_SWITCH1
    if (!*keys || strncmp(source, "sdmc:/", 6) || strlen(source) >= IZ_IMPORT_PATH_CAP) return false;
    IzNszImport job = {.keys_path = keys, .preview = out, .preview_cover = cover};
    strcpy(job.source, source);
    r129_iz_nsz_import(&job);
    return job.succeeded;
#else
    (void)source;
    (void)keys;
    (void)cover;
    return false;
#endif
}

bool iz_queue_switch1(const char *self, const char *path, IzLaunchError *report) {
    report->stage = "Switch 1 · NX BreRun r129";
#ifndef IZ_HAS_SWITCH1
    (void)self;
    (void)path;
    report->reason = "This build does not include the Switch 1 runtime.";
    return false;
#else
    if (!self || strncmp(self, "sdmc:/", 6) || strchr(self, '"') ||
        !envHasNextLoad() || smGetServiceOverride(smEncodeName("ldr:ro")) == INVALID_HANDLE) {
        report->reason = "The current session does not provide the homebrew module loader (ldr:ro).";
        return false;
    }
    char args[1792];
    if (path) {
        char folder[512];
        if (!iz_switch1_source(path)) {
            report->reason = "Select a base NSZ, NSP or XCI in Games/Switch1.";
            return false;
        }
        iz_switch1_import(path, folder, &report->title);
        static const char alphabet[] = "0123456789abcdef";
        const int prefix = snprintf(args, sizeof(args), "\"%s\" --nsz=", self);
        if (prefix < 0 || (size_t)prefix + 2 * strlen(path) + 40 >= sizeof(args)) {
            report->reason = "The Switch 1 launch path is too long.";
            return false;
        }
        size_t used = (size_t)prefix;
        for (const unsigned char *byte = (const unsigned char *)path; *byte; ++byte) {
            args[used++] = alphabet[*byte >> 4];
            args[used++] = alphabet[*byte & 15];
        }
        snprintf(args + used, sizeof(args) - used, " room=%u shader-refresh=0", iz_switch1_room(self, report->title));
    } else if (snprintf(args, sizeof(args), "\"%s\" --switch1-menu", self) >= (int)sizeof(args)) {
        report->reason = "The launcher path is too long.";
        return false;
    }
    report->result = envSetNextLoad(self, args);
    if (R_SUCCEEDED(report->result)) return true;
    report->reason = "The homebrew loader did not accept the NX BreRun r129 launch request.";
    return false;
#endif
}
