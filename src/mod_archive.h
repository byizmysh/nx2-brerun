#pragma once
#include <stddef.h>
#include <string.h>
#include <strings.h>

/* Only complete, single-file mod containers. Numbered volumes are not uploads. */
static inline size_t iz_mod_archive_suffix(const char *name) {
    const size_t n = strlen(name);
    if (n > 4 && !strcasecmp(name + n - 4, ".zip")) return 4;
    if (n > 3 && !strcasecmp(name + n - 3, ".7z")) return 3;
    return 0;
}
