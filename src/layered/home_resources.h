#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint64_t program, bytes, catalog;
    unsigned files;
    bool enabled;
    char pack[96];
} IzHomePack;
bool iz_home_resource_review(const char *data, uint64_t title, const char *pack, IzHomePack *out, char *error, size_t room);
bool iz_home_resource_change(const char *data, uint64_t title, const IzHomePack *review, char *error, size_t room);
bool iz_home_recover_game(const char *data, uint64_t title, char *error, size_t room);
bool iz_home_installed(uint64_t title, uint64_t program);
#ifdef __cplusplus
}
#endif
