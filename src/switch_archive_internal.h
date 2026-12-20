#ifndef IZ_SWITCH_ARCHIVE_INTERNAL_H
#define IZ_SWITCH_ARCHIVE_INTERNAL_H

#include "nup_parts.h"
#include "switch_archive.h"
#include <stdio.h>

bool iz_sd_open_parts(IzSwitchArchive *archive, const char *path);
struct IzSwitchArchive {
    NupParts parts;
    NupPartName naming;
    char path[IZ_ARCHIVE_PATH_CAP];
    /* Preserve each on-card suffix: split dumps may mix .001 and .02. */
    char suffixes[NUP_PART_LIMIT][10];
    size_t base_length;
    FILE *file;
    unsigned active;
    uint64_t stamp;
};

#endif
