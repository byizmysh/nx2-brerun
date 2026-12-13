#pragma once

// A BreRun-created game folder remains unavailable until its files and
// published directory have both been committed to the SD card. Older folders
// have no intent marker and keep their existing compatibility path.
#define IZ_PREPARE_INTENT_NAME ".brerun-prepare-v2"
#define IZ_PREPARE_READY_NAME ".brerun-ready-v2"
#define IZ_PREPARE_READY_TEMP_NAME ".brerun-ready-v2.pending"
#define IZ_PREPARE_RECORD "NX2-BRERUN-PREPARED-V2\n"
#define IZ_PREPARE_EXEFS_INVENTORY_NAME ".brerun-exefs-inventory-v1"
#define IZ_PREPARE_EXEFS_INVENTORY_FIELD "exefs_inventory=1\n"
#define IZ_PREPARE_EXEFS_CONTENT_NAME ".brerun-exefs-content-v1"
#define IZ_PREPARE_EXEFS_CONTENT_FIELD "exefs_content=1\n"
#define IZ_PREPARE_DAMAGED_NAME ".brerun-romfs-damaged-v1"
#define IZ_PREPARE_DAMAGED_RECORD "NX2-BRERUN-ROMFS-MISMATCH-V1\n"
