#pragma once

#include "nup.h"

bool nup_check_game(NupSource, uint64_t expected_title, const char **error);

typedef struct {
    uint64_t id;
    uint32_t version;
    uint16_t layers;
    bool conflict;
} BrCheckedAddon;

typedef struct {
    uint64_t id;
    uint32_t version;
    bool update, exefs, romfs, included, selected;
} BrCheckedProgram;

// A null verify callback keeps the structural check fast. A full pass
// consumes the already validated index without reopening any part.
typedef struct BrImageCheck {
    char text[1024];
    unsigned parts;
    bool (*cancelled)(void *context);
    void *context;
    const char *(*verify)(const Nup *,struct BrImageCheck *);
    void (*progress)(void *context,uint64_t checked,uint64_t total,uint32_t file,uint32_t count);
    char detail[384];
    unsigned addon_count;
    BrCheckedAddon addons[NUP_PACKAGE_LIMIT];
    unsigned program_count;
    BrCheckedProgram programs[NUP_PACKAGE_LIMIT];
} BrImageCheck;
const char *br_verify_nup_data(const Nup *, BrImageCheck *);
bool nup_inspect_game(NupSource, uint64_t expected_title, BrImageCheck *, const char **error);
