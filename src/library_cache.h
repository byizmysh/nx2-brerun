#ifndef IZ_LIBRARY_CACHE_H
#define IZ_LIBRARY_CACHE_H

#include "cover.h"
#include "display_text.h"
#include "nup.h"
#include <stdint.h>

typedef struct {
    char name[512];
    char alias[128];
    uint64_t source_art, custom_art;  /* Display only. Never written to the discovery index. */
    // A non-terminated 16-byte Switch version needs a separate terminator in RAM.
    char title[128], display_version[NUP_DISPLAY_VERSION_SIZE+1];
    uint64_t bytes, title_id, cover_offset, source_key, art_key;
    uint32_t cover_size, package_version, parts;
    bool directory, loose, needs_exefs, nup, split, incomplete, archive, layered_only, switch1, layered_prepared;
    bool switch2_edition, collection, arm32;
    uint32_t manual_rank; // Derived only from the presentation database.
    bool favorite, hidden; /* UI flags, not part of the index. */
    NupAddonStatus nup_addons;
    char nup_index[NUP_INDEX_HEX_SIZE];
} IzLibraryEntry;

// Container format is independent of program generation. The switch1 flag
// selects the NSP/XCI reader and must never be set on a NUP.
static inline bool br_second_generation(const IzLibraryEntry *e) {
    return e->switch2_edition || (e->title_id >> 56) == 4;
}

typedef struct {
    char path[512];
    uint32_t offset;   /* Vertical position of the selected card within the grid. */
    uint64_t member;   /* Base Title ID when an XCI path is shared. */
} IzLibraryFocus;

// Bounded history of launch requests, never evidence that a game ran.
// A key is only a display rank. Launch and cursor recovery use the full path.
enum { BR_RECENT_CAPACITY=32 };
typedef struct { uint64_t keys[BR_RECENT_CAPACITY]; } BrRecent;
static inline uint64_t br_recent_key(const char *path,uint64_t member) {
    uint64_t key=UINT64_C(14695981039346656037);
    for (;*path;path++) key=(key ^ (unsigned char)*path)*UINT64_C(1099511628211);
    key^=member;
    return key ? key : 1;
}
bool iz_library_focus_history(const char *dir, IzLibraryFocus *out, BrRecent *recent);
extern const char *iz_library_roots[];
// Load once before workers start. The chosen path becomes active on the next start.
bool br_library_extra_load(const char *self);
const char *br_library_extra_root(void);
bool br_library_extra_missing(void);
const char *br_library_extra_check(const char *path);
const char *br_library_extra_save(const char *self, const char *path);

bool iz_library_game_path(const char *relative_path);
bool iz_library_prepared_revision(const char *relative_path, uint64_t title, const char *index);
uint64_t iz_library_archive_tag(const char *name);
bool iz_library_update_file(const char *path);
bool iz_library_addon_file(const char *path);
bool iz_library_switch1_import_dir(const char *relative_path);
size_t iz_library_filter_switch1(IzLibraryEntry *, size_t count);
bool iz_library_cache_open(const char *self, char path[512]);
bool iz_library_focus_read(const char *dir, IzLibraryFocus *out);
/* A nonzero revision identifies a change made by this launch attempt. */
uint64_t iz_library_focus_write(const char *dir, const IzLibraryFocus *focus);
void iz_library_focus_cancel(const char *dir, uint64_t revision, const IzLibraryFocus *expected);
bool iz_library_cache_read(const char *, IzLibraryEntry **, size_t *, uint64_t *);
bool iz_library_cache_write(const char *, const IzLibraryEntry *, size_t, uint64_t *);
/* The callback runs after the temporary index is closed and before publication. */
bool iz_library_cache_write_checked(const char *, const IzLibraryEntry *, size_t count, uint64_t *generation,
                                    bool (*current)(void *), void *context);
bool iz_library_cover_read(const char *, uint64_t key, Cover *);
bool iz_library_cover_write(const char *, uint64_t key, const Cover *);
bool iz_library_cover_exists(const char *, uint64_t key);
void iz_library_cover_forget(const char *, uint64_t key);

#endif
