#ifndef IZ_GAME_MEMORY_H
#define IZ_GAME_MEMORY_H

#include "nup.h"

enum { IZ_GAME_STACK_MAX = 16u << 20 };

typedef struct {
    unsigned heap_mib, apart_mib, slack_mib, remote_mib, system_kib, stack_bytes;
} IzGameMemory;

static inline unsigned iz_npdm_stack_bytes(const void *header, size_t size) {
    const unsigned char *p = header;
    if (!p || size < 0x20 || p[0] != 'M' || p[1] != 'E' || p[2] != 'T' || p[3] != 'A') return 0;
    const uint32_t bytes = iz_le32(p + 0x1c);
    // Keep an oversized request intact for the launch diagnostic; rounding it
    // here could turn it into zero, which means no requirement was provided.
    if (bytes > IZ_GAME_STACK_MAX) return bytes;
    return bytes >= 0x4000 ? (bytes + 0xfff) & ~0xfffu : 0;
}

/* Guest-visible heap allowance. The host allocation and its real upper bound stay independent. */
static inline uint64_t iz_visible_game_heap(unsigned reported_mib, uint64_t automatic) {
    return reported_mib ? (uint64_t)reported_mib << 20 : automatic;
}

IzGameMemory iz_game_memory(const Nup *, const NupPackage *const *, size_t, const NupPackage *);
IzGameMemory iz_image_game_memory(NupSource, const void *, size_t);

#endif
