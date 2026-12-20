#ifndef IZ_ARCHIVE_TAG_H
#define IZ_ARCHIVE_TAG_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static inline uint64_t iz_archive_title_tag(const char *name) {
    for (const char *tag = strchr(name, '['); tag; tag = strchr(tag + 1, '[')) {
        const char *end = strchr(tag + 1, ']');
        if (!end || end - tag != 17 || strspn(tag + 1, "0123456789abcdefABCDEF") != 16) continue;
        const uint64_t title = strtoull(tag + 1, NULL, 16);
        if ((title >> 56) == 1 || (title >> 56) == 4) return title;
    }
    return 0;
}

#endif
