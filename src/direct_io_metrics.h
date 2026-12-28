// SPDX-License-Identifier: GPL-2.0-only
#pragma once
// Opportunistic statistics only. Never wait for a competing reader.
#include <stdint.h>
typedef struct {
    uint64_t bytes, us;
    uint32_t reads, pauses, worst_ms, errors, hits, misses;
} BrStream;
static BrStream br_stream;
static unsigned br_stream_lock;
static inline int br_stream_take(void) {
    return !__atomic_exchange_n(&br_stream_lock,1,__ATOMIC_ACQUIRE);
}
static inline void br_stream_drop(void) {
    __atomic_store_n(&br_stream_lock,0,__ATOMIC_RELEASE);
}
void br_stream_read(uint64_t bytes,uint64_t us,int failed) {
    if (!br_stream_take()) return;
    if (failed) br_stream.errors++;
    else {
        br_stream.bytes+=bytes;
        br_stream.us+=us;
        br_stream.reads++;
        if (us>=50000) br_stream.pauses++;
        if (us/1000>br_stream.worst_ms)
            br_stream.worst_ms=us/1000>UINT32_MAX?UINT32_MAX:(uint32_t)(us/1000);
    }
    br_stream_drop();
}
void br_stream_shader(int translated) {
    if (!br_stream_take()) return;
    if (translated) br_stream.hits++;
    else br_stream.misses++;
    br_stream_drop();
}
