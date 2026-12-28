#ifndef IZ_NUP_H
#define IZ_NUP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nup_limits.h"

#define NUP_NONE UINT32_MAX
#define NUP_NAME_LIMIT 255
#define NUP_DISPLAY_VERSION_SIZE 16
#define NUP_INDEX_HEX_SIZE 65
#define NUP_MISSING_PROGRAM "No program in this NUP. Choose the base game."
#define NUP_MISSING_ID "No game ID found in this NUP."
#define NUP_INCOMPLETE_MESSAGE "This NUP is incomplete. Check the transfer and split parts."

typedef bool (*NupRead)(void *, uint64_t, void *, size_t);
typedef bool (*NupHash)(const void *, size_t, const unsigned char *);
typedef struct {
    NupRead read;
    NupHash hash;
    void *user;
    uint64_t size;
} NupSource;

typedef struct {
    const char *name;
    uint32_t name_size;
    uint64_t offset, stored, size;
    const unsigned char *hash;
    unsigned codec;
} NupFile;

typedef struct {
    uint64_t id, meta_at;
    uint32_t root, exefs, romfs, version, meta_size;
    unsigned kind;
} NupPackage;

typedef struct {
    NupSource source;
    unsigned char *table;
    size_t table_size, files_at, children_at, children_count;
    const char *names;
    size_t names_size;
    uint32_t package_count, dir_count, file_count;
    uint64_t data_at;
    NupPackage packages[NUP_PACKAGE_LIMIT];
} Nup;

static inline unsigned nup_addon_index(const NupPackage *package) {
    return package->kind == 2 && package->romfs != NUP_NONE ? (unsigned)(package->id & 0xfff) : 0;
}

typedef enum { NUP_ADDONS_UNKNOWN, NUP_ADDONS_NONE, NUP_ADDONS_PRESENT } NupAddonStatus;

typedef struct {
    const char *name;
    uint32_t name_size, first, count;
} NupDir;

typedef struct {
    uint64_t size, title_id, cover_offset;
    uint32_t cover_size, package_version;
    char title[128], display_version[NUP_DISPLAY_VERSION_SIZE];
    char index_digest[NUP_INDEX_HEX_SIZE];
    NupAddonStatus addons;
    bool split, incomplete, switch2_edition, missing_program;
    // Static message for the scan log when no selectable program was found.
    const char *rejection;
} NupPreview;

uint32_t iz_le32(const void *);
uint64_t iz_le64(const void *);
void iz_put32(void *, uint32_t);
void iz_put64(void *, uint64_t);
bool iz_span(uint64_t offset, uint64_t bytes, uint64_t size);

bool nup_open(Nup *, NupSource, const char **error);
bool nup_check_index(const Nup *, const char **error);
bool nup_preview(NupSource, NupPreview *);
void nup_close(Nup *);
bool nup_dir(const Nup *, uint32_t, NupDir *);
bool nup_file(const Nup *, uint32_t, NupFile *);
uint32_t nup_child(const Nup *, uint32_t);
uint32_t nup_find_file(const Nup *, uint32_t, const char *);
size_t nup_layers(const Nup *, const NupPackage **);
const NupPackage *nup_program(const Nup *, const NupPackage *const *, size_t, uint64_t *title);
void nup_display_version(const Nup *, const NupPackage *const *, size_t,
                         char version[NUP_DISPLAY_VERSION_SIZE]);
bool nup_read_file(const Nup *, const NupFile *, void *, size_t);

#endif
