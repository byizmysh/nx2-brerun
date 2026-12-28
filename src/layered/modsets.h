#pragma once
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <strings.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint64_t program;
    bool enabled, present, romfs, disabled_flag, image, code, cheats, manual;
    char root[128], message[192];
} IzAtmosphereMods;
// Read-only discovery for this game's exact ID. Missing preference means enabled.
bool iz_atmosphere_inspect(const char *data, IzAtmosphereMods *out);
bool iz_atmosphere_set_enabled(const char *data, bool enabled);
// Visits Atmosphere RomFS, game-local romfs/, then named sets (or the fallback).
typedef bool (*IzVisitModDir)(void *context, const char *path, bool flat);
int iz_modsets_visit(const char *data, const char *fallback, IzVisitModDir visit, void *context,
                     char *error, size_t capacity);
// Read the current on-card selection without resuming or modifying an import.
int iz_modsets_inspect_roots(const char *data, const char *fallback, IzVisitModDir visit, void *context,
                             char *error, size_t capacity);
// Counts selected roots, including an active Atmosphere resource folder.
int iz_modsets_enabled(const char *data);
bool iz_mod_resource_path(const char *relative);

static inline bool iz_modset_flat_metadata(const char *name) {
    return !strcasecmp(name, "aoc") || !strcasecmp(name, "about.txt") || !strcasecmp(name, "Code") ||
           !strcasecmp(name, "exefs") || !strcasecmp(name, "exefs_patches");
}
typedef struct {
    unsigned count;
    int slot;
    bool missing, fallback;
    char names[192], profile[65];
} IzModSummary;
// Read saved preferences without starting an editor or recovering/writing any files.
bool iz_modsets_summary(const char *data, IzModSummary *out);
// Capture the requested order once. The caller retains it across preparation and launch.
enum { IZ_MOD_REPORT_CAP = 1536 };
void iz_modsets_request_report(const char *data, bool skip, bool fallback, char out[IZ_MOD_REPORT_CAP]);
typedef struct IzModFiles IzModFiles;
typedef bool (*IzModReadContinue)(void *context);
// Capture the editor's priority order and slot without reading the card.
IzModFiles *iz_modfiles_create(const char *data, int row);
bool iz_modfiles_read(IzModFiles *files, IzModReadContinue keep_reading, void *context);
void iz_modfiles_free(IzModFiles *files);
const char *iz_modfiles_profile(const IzModFiles *files);
const char *iz_modfiles_note(const IzModFiles *files);
const char *iz_modfiles_about(const IzModFiles *files);
int iz_modfiles_count(const IzModFiles *files);
const char *iz_modfiles_path(const IzModFiles *files, int row);
const char *iz_modfiles_status(const IzModFiles *files, int row);

// Reload the selection before opening the editor. While a HOME worker refreshes
// the list, the menu displays its progress and resumes editing after it finishes.
bool iz_modsets_edit(const char *data);
int iz_modsets_count(void);
const char *iz_modset_name(int row);
bool iz_modset_selected(int row);
bool iz_modset_missing(int row);
void iz_modset_toggle(int row);
int iz_modset_move(int row, int direction);
bool iz_modsets_save(void);
// Disable the exact local pack before its confirmed deletion; profiles remain intact.
bool iz_modset_disable_for_removal(const char *data, const char *name);
// In-memory only; successful saves and reloads clear this flag.
bool iz_modsets_dirty(void);
int iz_modsets_binding(const char *data);
// Update only the current mod selection. Return 0 when it has no slot binding,
// 1 when the requested slot is effective, or -1 on a read or write failure.
int iz_modsets_rebind_if_set(const char *data, unsigned slot);
int iz_modsets_edit_binding(void);
bool iz_modsets_unbind(void);
bool iz_modprofiles_list(void);
int iz_modprofiles_count(void);
const char *iz_modprofile_name(int row);
int iz_modprofile_slot(int row);
bool iz_modprofile_save(const char *name, int slot, bool replace);
bool iz_modprofile_apply(int row);
bool iz_modprofile_delete(int row);
#ifdef __cplusplus
}

#include <string>
#include <vector>
void iz_modsets_matching_profile(const std::string &data, const std::vector<std::string> &order,
                                 int slot, char out[65], IzModReadContinue keep_reading = nullptr,
                                 void *context = nullptr);
#endif
