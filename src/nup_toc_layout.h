#ifndef IZ_NUP_TOC_LAYOUT_H
#define IZ_NUP_TOC_LAYOUT_H
#include "nup_limits.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t dirs_at, files_at, children_at, children_count;
} IzNupTocLayout;

/* Bound the counts before multiplying. Shared by Direct and LayeredFS. */
static inline bool iz_nup_toc_layout(uint64_t bytes, uint32_t packages,
                                    uint64_t dirs, uint64_t files,
                                    uint64_t names_at, uint64_t names_size,
                                    IzNupTocLayout *out) {
    if (bytes < 48 || bytes > NUP_TOC_LIMIT || !packages || packages > NUP_PACKAGE_LIMIT ||
        !dirs || dirs > NUP_NODE_LIMIT || files > NUP_NODE_LIMIT) return false;
    const uint64_t dirs_at = 48 + 64 * (uint64_t)packages;
    const uint64_t files_at = dirs_at + 24 * dirs;
    const uint64_t children_at = files_at + 80 * files;
    if (children_at > names_at || names_at > bytes || names_size > bytes - names_at ||
        (names_at - children_at) % 4 || (names_at - children_at) / 4 > 2 * NUP_NODE_LIMIT) return false;
    if (out) *out = (IzNupTocLayout){dirs_at, files_at, children_at, (names_at - children_at) / 4};
    return true;
}
#endif
