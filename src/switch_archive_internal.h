#ifndef IZ_SWITCH_ARCHIVE_INTERNAL_H
#define IZ_SWITCH_ARCHIVE_INTERNAL_H

#include "nup_parts.h"
#include "switch_archive.h"
#include <stdio.h>

struct IzSwitchArchive {
    NupParts parts;
    NupPartName naming;
    char path[IZ_ARCHIVE_PATH_CAP];
    FILE *file;
    unsigned active;
    uint64_t stamp;
};

#endif
