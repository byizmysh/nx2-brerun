// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "addon_catalog.h"
#include "../switch1/archive_preview.h"

enum { IZ_DLC_LIMIT = 128 };
typedef struct {
    uint64_t id;
    char name[96], source[512];
    bool enabled, prepared, duplicate;
} IzDlcRow;

typedef struct {
    uint64_t game;
    uint32_t version;
    bool version_known;
    unsigned count;
    IzDlcRow rows[IZ_DLC_LIMIT];
} IzDlcList;

typedef bool (*IzDlcExtract)(const char *source, IzDlcRequest *job, char *error, size_t capacity);

// Only the content manager needs every path for a duplicate DLC ID.
typedef struct {
    uint64_t id;
    unsigned count;
    char files[IZ_DLC_LIMIT][512];
} IzDlcSources;
// A worker-local, display-only inventory. Launch and deletion always rescan.
typedef struct IzDlcIndex IzDlcIndex;
void iz_dlc_index_drop(IzDlcIndex **index);
bool iz_dlc_card_scan(IzDlcList *,const char *,const char *,IzDlcIndex **index);
bool iz_dlc_sources(IzDlcList *list, const char *source, const char *data, IzDlcSources *copies);
bool iz_dlc_review_prepared(const char *data,uint64_t game,const IzDlcRow *row,uint64_t *stamp,uint64_t *bytes);
bool iz_dlc_remove_prepared(const char *data,uint64_t game,const IzDlcRow *row,uint64_t stamp);
bool iz_dlc_scan(IzDlcList *list, const char *source, const char *data);
bool iz_dlc_toggle(const IzDlcList *list, unsigned row, const char *data);
bool iz_dlc_prepare(const IzDlcList *list, const char *data, IzDlcExtract extract,
                    IzDlcRequest *request, char *error, size_t capacity);
bool iz_dlc_catalog(const char *data, uint64_t game, IzAddonCatalog *out, uint32_t *required);
#ifdef IZ_HAS_SWITCH1
bool iz_dlc_for_launch(const char *source, const char *data, uint64_t game, IzDlcRequest *request,
                       IzAddonCatalog *catalog, char *error, size_t capacity);
#endif
