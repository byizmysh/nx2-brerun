#include "switch1/archive_preview.h"
#ifdef IZ_HAS_SWITCH1
#include "nsz_import.h"
extern bool r129_iz_nsz_member_ready(const char *, uint64_t, char *, size_t, bool *);
extern void r129_iz_nsz_import(void *);
#include "nsp_convert.h"
bool iz_switch1_nsp_stream(const char *source, const char *keys, BrNspRequest *request, char error[256]) {
    if (!keys || !*keys || strncmp(source,"sdmc:/",6) || strlen(source)>=IZ_IMPORT_PATH_CAP) return false;
    IzSwitchArchivePreview preview = {.conversion=request};
    IzNszImport job = {.keys_path=keys, .preview=&preview};
    strcpy(job.source,source);
    r129_iz_nsz_import(&job);
    if (!job.succeeded && job.error[0]) snprintf(error,256,"%.255s",job.error);
    return job.succeeded;
}
#endif

bool iz_switch1_source(const char *path) {
#ifndef IZ_HAS_SWITCH1
    (void)path;
    return false;
#else
    if (strncmp(path, "sdmc:/", 6) || !iz_library_game_path(path + 6)) return false;
    const char *name = strrchr(path, '/') + 1;
    return iz_archive_first(name) && !iz_library_update_file(name);
#endif
}

bool iz_switch1_import_flags(const char *path, char folder[512], uint64_t *title, unsigned char *flags) {
    return iz_switch1_import_member(path, 0, folder, title, flags);
}

bool iz_switch1_import_member(const char *path, uint64_t member, char folder[512], uint64_t *title, unsigned char *flags) {
    *title = 0;
    if (flags) *flags = 0;
#ifndef IZ_HAS_SWITCH1
    (void)path;
    (void)member;
    (void)folder;
    return false;
#else
    if (!iz_switch1_source(path) || !r129_iz_nsz_member_ready(path, member, folder, 512, NULL)) return false;
    unsigned char npdm[128];
    const uint64_t base = read_npdm(folder, npdm);
    if (base >> 56 != 1 || (member && base != member)) return false;
    if (flags) *flags = npdm[0x0c];
    *title = base;
    return true;
#endif
}

bool iz_switch1_import(const char *path, char folder[512], uint64_t *title) {
    return iz_switch1_import_flags(path, folder, title, NULL);
}

static bool switch1_update_file(const char *source, char path[512], uint64_t *bytes, uint64_t *stamp, bool selected) {
#ifdef IZ_HAS_SWITCH1
    IzSwitchArchive archive;
    if (!strncmp(source, "sdmc:/", 6) &&
        (selected ? iz_archive_find_update(source, path) : iz_archive_find_update_source(source, path)) > 0 &&
        iz_archive_open(&archive, path)) {
        *bytes = iz_archive_size(&archive);
        if (stamp) *stamp = archive.stamp;
        iz_archive_close(&archive);
        return true;
    }
#else
    (void)selected;
    (void)source;
    (void)bytes;
    (void)stamp;
#endif
    path[0] = 0;
    return false;
}

bool iz_switch1_update_file(const char *source, char path[512], uint64_t *bytes, uint64_t *stamp) {
    return switch1_update_file(source, path, bytes, stamp, true);
}
bool iz_switch1_update_available(const char *source, char path[512], uint64_t *bytes, uint64_t *stamp) {
    return switch1_update_file(source, path, bytes, stamp, false);
}

bool iz_switch1_member_preview(const char *source, const char *keys, uint64_t member, bool cover, bool updates, const char *patch,
                                    IzSwitchArchivePreview *out) {
    *out = (IzSwitchArchivePreview){.inspect_updates = updates, .inspect_path=patch};
#ifdef IZ_HAS_SWITCH1
    if (!*keys || strncmp(source, "sdmc:/", 6) || strlen(source) >= IZ_IMPORT_PATH_CAP) return false;
    IzNszImport job = {.keys_path = keys, .preview = out, .preview_cover = cover, .member = member};
    strcpy(job.source, source);
    r129_iz_nsz_import(&job);
    return job.succeeded;
#else
    (void)source;
    (void)keys;
    (void)member;
    (void)cover;
    return false;
#endif
}

bool iz_switch1_archive_preview(const char *source, const char *keys, bool cover, IzSwitchArchivePreview *out) {
    return iz_switch1_member_preview(source, keys, 0, cover, false, NULL, out);
}

bool iz_switch1_patch_preview(const char *source, const char *keys, const char *patch, IzSwitchArchivePreview *out) {
    if (!patch || !*patch || strlen(patch)>=512) return false;
    return iz_switch1_member_preview(source, keys, 0, false, true, patch, out);
}

bool iz_switch1_update_preview(const char *source, const char *keys, IzSwitchArchivePreview *out) {
    return iz_switch1_member_preview(source, keys, 0, false, true, NULL, out);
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
            report->reason = "Select a base NSZ, NSP or XCI in a library folder.";
            return false;
        }
        unsigned char flags;
        if (iz_switch1_import_flags(path, folder, &report->title, &flags) && !(flags & 1)) {
            report->reason = "This is a 32-bit Switch game. Choose native LayeredFS with a matching 32-bit donor.";
            return false;
        }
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
