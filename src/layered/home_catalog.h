#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint64_t id;
    char name[128];
} IzHomeTitle;

typedef struct {
    uint64_t program;
    uint32_t version;
    bool patch;
} IzHomeRevision;

bool iz_home_titles_refresh(void);
int iz_home_titles_count(void);
const IzHomeTitle *iz_home_title_at(int index);
bool iz_home_versions_refresh(uint64_t title);
int iz_home_versions_count(void);
const IzHomeRevision *iz_home_version_at(int index);
bool iz_home_version_current(int index);
bool iz_home_versions_have_base(void);
bool iz_home_version_matches(uint64_t title, const IzHomeRevision *selected);
void iz_home_catalog_close(void);
#ifdef __cplusplus
}
#endif
