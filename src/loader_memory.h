// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>

// libounce measures pages managed by the allocator, not free system RAM.
// This is an observed low-water mark, not a safe upper bound on future use.
typedef struct {
    uint64_t total, least_free;
    unsigned samples;
} BrLoaderHeap;

static inline void br_heap_observe(BrLoaderHeap *s, uint64_t total, uint64_t available) {
    if (!total || available > total || (s->samples && s->total != total)) return;
    if (!s->samples || available < s->least_free) s->least_free = available;
    s->total = total;
    ++s->samples;
}

#if defined(BR_RECORD_HEAP) && __has_include(<switch2/memory/heap.h>)
#include <switch2/memory/heap.h>
#define BR_HEAP_METRICS 1
extern BrLoaderHeap br_loader_heap;
static inline void br_loader_sample(void) {
    br_heap_observe(&br_loader_heap, heapGetTotalSize(), heapGetFreeSize());
}
#else
static inline void br_loader_sample(void) {}
#endif
