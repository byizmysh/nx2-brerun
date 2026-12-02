#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "home_catalog.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint64_t application, program, bytes, catalog;
    unsigned files;
    bool enabled, version_bound;
    IzHomeRevision revision;
    char data[256], pack[96];
} IzHomePack;
/* data identifies the exact owner of an installed row or the source of a local row. */
typedef struct {
    const char *data, *name;
    bool active, missing;
} IzHomePackRow;
struct IzTitleDataCandidates;
bool iz_home_packs_edit(const char *data, const struct IzTitleDataCandidates *folders, uint64_t program);
int iz_home_packs_count(void);
IzHomePackRow iz_home_pack_at(int row);
uint64_t iz_home_confirmed_program(void);
bool iz_home_visit_active_packs(const char *data, uint64_t program, void (*visit)(void *, const char *name), void *context);
/* A revision supplied by the HOME catalog also binds the action to the row's displayed state. */
bool iz_home_resource_review(const IzHomePackRow *row, uint64_t title, const IzHomeRevision *revision,
                             IzHomePack *out, char *error, size_t room);
bool iz_home_resource_change(const char *data, uint64_t title, const IzHomePack *review, char *error, size_t room);
bool iz_home_recover_game(const char *data, uint64_t title, char *error, size_t room);
bool iz_home_installed(uint64_t title, uint64_t program);
#ifdef __cplusplus
}
#endif
