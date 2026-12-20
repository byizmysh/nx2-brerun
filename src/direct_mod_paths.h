#ifndef BR_DIRECT_MOD_PATHS_H
#define BR_DIRECT_MOD_PATHS_H
#include <errno.h>
#include <stddef.h>
#include <string.h>

/* A filename from the directory must fit in full, including its terminator. */
static inline int br_mod_path(char *out, size_t cap, const char *folder, const char *name) {
    if (!cap) return 0;
    out[0] = 0;
    if (!folder || !*folder || !name || !*name || strpbrk(name, "/\\:") ||
        !strcmp(name, ".") || !strcmp(name, "..")) return 0;
    size_t base = 0;
    while (base < cap && folder[base]) ++base;
    if (cap - base < 3) return 0;
    const size_t room = cap - base - 1;
    size_t leaf = 0;
    while (leaf < room && name[leaf]) ++leaf;
    if (leaf >= room) return 0;
    memcpy(out, folder, base);
    out[base] = '/';
    memcpy(out + base + 1, name, leaf + 1);
    return 1;
}
#endif
