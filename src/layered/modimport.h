#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define IZ_MODIMPORT_WORK "/.brerun-mod-import"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    char name[96];
    uint64_t bytes, catalog, previous, program;
    unsigned files;
} IzModArchive;
bool iz_modarchives_list(const char *data, char *error, size_t room);
int iz_modarchives_count(void);
const char *iz_modarchive_name(int row);
bool iz_modarchive_inspect(const char *data, const char *archive, uint64_t program, IzModArchive *info, char *error, size_t room);
bool iz_modarchive_install(const char *data, const char *archive, uint64_t program, const IzModArchive *reviewed,
                           void (*progress)(void *, const char *), void *context, char *error, size_t room);
bool iz_modarchive_recover(const char *data, char *error, size_t room);
typedef struct {
    char name[201];
    uint64_t bytes, catalog;
    unsigned files;
    bool archive;
} IzModRemoval;
bool iz_mod_remove_review(const char *data, const char *name, bool archive, IzModRemoval *, char *error, size_t room);
bool iz_mod_remove(const char *data, const IzModRemoval *, char *error, size_t room);
#ifdef __cplusplus
}
#endif
