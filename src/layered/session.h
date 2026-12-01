#ifndef IZ_LAYERED_SESSION_H
#define IZ_LAYERED_SESSION_H

#include "bridge.h"

enum { IZ_LAYERED_CHOICES = 256, IZ_LAYERED_ARCHIVE_TITLES = 32 };
#define IZ_LAYERED_STATUS_LOG "layered-status.txt"
enum { IZ_LAYERED_IMPORT_ROW = 8, IZ_LAYERED_KEEP_ROW, IZ_LAYERED_START_ROW, IZ_LAYERED_ROWS };
typedef enum {
    IZ_LFS_SETTINGS, IZ_LFS_DEFAULTS, IZ_LFS_DUPLICATES, IZ_LFS_CHOOSE_ARCHIVE, IZ_LFS_CHOOSE_DONOR, IZ_LFS_EXTRACT, IZ_LFS_EXTRACTING,
    IZ_LFS_CONFIRM_SAVE, IZ_LFS_CONFIRM_BITS, IZ_LFS_CONFIRM_SERVICES, IZ_LFS_ENLARGE, IZ_LFS_START,
    IZ_LFS_MESSAGE, IZ_LFS_CONFIRM_IMPORT, IZ_LFS_CONFIRM_DUPLICATES, IZ_LFS_DELETE_DUPLICATES,
    IZ_LFS_CONFIRM_COPY
} IzLayeredScreen;

typedef struct {
    uint64_t tick, done, total;
    double rate;
    unsigned seconds;
} IzCopyEstimate;

typedef struct {
    LfsSupport support;
    LfsPreview preview;
    IzLayeredSettings settings, defaults;
    IzLayeredMetadata metadata;
    IzSwitchCopy previous_copy;
    IzLayeredProgress extraction;
    IzCopyEstimate copy_estimate;
    IzLayeredScreen screen;
    char path[512], keys[512], settings_root[256], folder[256], data[256], slot[256], self_slot[256], mods[256];
    char nsz_cache[512], nsz_target[256], romfs_source[544];
    char name[128], message[640];
    uint64_t id, unpack_bytes, archive_title, import_bytes, copy_bytes, free_bytes;
    bool free_known, keep_previous;
    bool archive, direct, nsz, nsz_importing, settings_only;
    bool reuse_romfs, keep_prepared, replace_previous, preview_ready, save_ok, bits_ok, services_ok;
    int cursor, warning, donor_count, archive_count;
    uint64_t donors[IZ_LAYERED_CHOICES];
    char donor_names[IZ_LAYERED_CHOICES][80];
    IzLayeredArchiveEntry choices[IZ_LAYERED_ARCHIVE_TITLES];
} IzLayeredSession;

void iz_layered_open(IzLayeredSession *, const char *app, const char *path, const char *name,
                     uint64_t id, bool archive, bool direct, bool nsz);
void iz_layered_preview(IzLayeredSession *);
bool iz_layered_save_game_settings(IzLayeredSession *);
void iz_layered_measure_import(IzLayeredSession *);
void iz_layered_begin_unpack(IzLayeredSession *);
bool iz_layered_update_unpack(IzLayeredSession *, const char *app, bool cancel);
void iz_layered_stop_unpack(IzLayeredSession *);
void iz_layered_choose_archive(IzLayeredSession *, const char *app);
int iz_layered_start(IzLayeredSession *, const char *app);
const char *iz_layered_kind(const IzLayeredSession *);
void iz_layered_log_support(const char *app, const LfsSupport *);
bool iz_layered_game_data(const char *app, uint64_t title, bool switch1, char *out, size_t capacity);
bool iz_layered_duplicate(uint64_t id, const char *version);
bool iz_layered_extraction_ready(uint64_t title);
bool iz_layered_switch_ready(const char *imported, uint64_t title);
void iz_layered_import(IzLayeredSession *, const char *app);

#endif
