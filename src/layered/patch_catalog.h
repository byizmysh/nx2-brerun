#pragma once
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif
/* Reads the selected game's files and the documented kaiHEN patch directories.
   The worker owns the catalog while scanning; the menu reads it after join. */
void iz_patch_catalog_scan(const char *data, const char *prepared);
int iz_patch_catalog_count(void);
const char *iz_patch_catalog_summary(void);
const char *iz_patch_catalog_name(int row);
const char *iz_patch_catalog_status(int row);
const char *iz_patch_catalog_detail(int row);
#ifdef __cplusplus
}
#endif
