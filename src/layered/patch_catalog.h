#pragma once
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif
/* Reads the selected game's files and the documented kaiHEN patch directories.
   The worker owns the catalog while scanning; the menu reads it after join. */
typedef bool (*IzPatchHeader)(const char *name, const unsigned char *header, size_t bytes);
bool iz_patch_nup_headers(const char *path, IzPatchHeader visit);
int iz_direct_patch_module(const char *data, const unsigned char *build, unsigned char *image, size_t length);
void iz_patch_catalog_scan(const char *data, const char *prepared);
int iz_patch_catalog_count(void);
const char *iz_patch_catalog_summary(void);
const char *iz_patch_catalog_name(int row);
const char *iz_patch_catalog_status(int row);
const char *iz_patch_catalog_detail(int row);
typedef enum { IZ_PATCH_ORIGIN_UNREADABLE, IZ_PATCH_ORIGIN_NO_LIST, IZ_PATCH_ORIGIN_BAD_LIST,
               IZ_PATCH_ORIGIN_UNLISTED, IZ_PATCH_ORIGIN_MATCH } IzPatchOrigin;
/* These UI-only details reread the selected file and its selected game's optional source list. */
void iz_patch_source_open(int row, const char *data);
IzPatchOrigin iz_patch_source_state(void);
const char *iz_patch_source_digest(void);
int iz_patch_source_count(void);
const char *iz_patch_source_package(int record);
const char *iz_patch_source_location(int record);
bool iz_patch_catalog_can_toggle(int row);
bool iz_patch_catalog_held(int row);
bool iz_patch_catalog_toggle(const char *data, const char *prepared, int row, char *message, size_t room);
/* An unreadable selection makes the caller skip that optional staging step.
   A new scan replaces the selection from the previous game. */
bool iz_patch_prepare_selection(const char *data, const char *prepared);
bool iz_patch_file_selected(const char *name);
bool iz_patch_publish_selected(const char *name, const char *temporary, const char *final);
bool iz_patch_file_held(const char *name);
#ifdef __cplusplus
}
#endif
