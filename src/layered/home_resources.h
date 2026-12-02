#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "home_catalog.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint64_t program, bytes, catalog;
    unsigned files;
    bool enabled, version_bound;
    IzHomeRevision revision;
    char pack[96];
} IzHomePack;
uint64_t iz_home_confirmed_program(void);
bool iz_home_visit_active_packs(const char *data, uint64_t program, void (*visit)(const char *name));
bool iz_home_resource_review(const char *data, uint64_t title, const char *pack, IzHomePack *out, char *error, size_t room);
bool iz_home_resource_change(const char *data, uint64_t title, const IzHomePack *review, char *error, size_t room);
bool iz_home_recover_game(const char *data, uint64_t title, char *error, size_t room);
bool iz_home_installed(uint64_t title, uint64_t program);
#ifdef __cplusplus
}
#endif
