#ifndef IZ_SWITCH_ARCHIVE_PREVIEW_H
#define IZ_SWITCH_ARCHIVE_PREVIEW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IZ_SWITCH_SAVE_ALLOCATION_FILE "save-allocation.bin"

typedef struct {
    uint64_t game, id, bytes, member;
    uint32_t version, revision, required;
    bool version_known;
    char file[512];
    const char *reader_path;
    bool (*progress)(void *, uint64_t, uint64_t);
    void *context;
} IzDlcRequest;

typedef struct {
    IzDlcRequest *dlc;
    struct BrNspRequest *conversion;
    uint32_t base_version;
    unsigned member_count;
    uint64_t members[32]; // Base applications only, never patches or DLC.
    char name[128];
    uint64_t title, program_id;
    uint64_t save_size, save_journal;
    uint32_t update_version;
    bool embedded_update;
    const char *inspect_path;
    bool inspect_updates; // Metadata only: include an adjacent update even when it is off.
    char update_display_version[17]; // From the patch's own NACP, never the base fallback.
    unsigned char *icon;
    size_t icon_size;
    bool control_known;
    unsigned char control[0x4000]; // Original game's NACP, never the donor's.
} IzSwitchArchivePreview;

bool iz_switch1_member_preview(const char *source, const char *keys, uint64_t member, bool cover,
                               bool inspect, const char *patch, IzSwitchArchivePreview *out);
bool iz_switch1_archive_preview(const char *source, const char *keys, bool cover, IzSwitchArchivePreview *out);
bool iz_switch1_patch_preview(const char *source, const char *keys, const char *patch, IzSwitchArchivePreview *out);
bool iz_switch1_update_preview(const char *source, const char *keys, IzSwitchArchivePreview *out);
bool iz_switch1_update_available(const char *source, char path[512], uint64_t *bytes, uint64_t *stamp);
bool iz_switch1_update_file(const char *source, char path[512], uint64_t *bytes, uint64_t *stamp);

#endif
