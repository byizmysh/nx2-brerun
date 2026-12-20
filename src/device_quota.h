// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

// The SDK may call these on a guest thread. Avoid host TLS, unbounded waits
// and disk I/O under the guard. All critical sections are memory-only.
static inline int br_save_lock(unsigned *lock) {
    for (unsigned i=0;i<4096;i++)
        if (!__atomic_load_n(lock,__ATOMIC_RELAXED) &&
            !__atomic_exchange_n(lock,1,__ATOMIC_ACQUIRE)) return 1;
    return 0;
}
static inline void br_save_unlock(unsigned *lock) {
    __atomic_store_n(lock,0,__ATOMIC_RELEASE);
}

// The SD slot contains both kinds of data. Extending a device's logical
// quota must not change any profile's quota. Never reserve or resize the host.
typedef struct { int64_t data, journal; } BrDeviceQuota;
static inline BrDeviceQuota br_device_sizes(const void *src, size_t size) {
    BrDeviceQuota q={0};
    if (!src || size<16) return q;
    memcpy(&q,src,16);
    if (q.data<0 || q.journal<0 || q.data>INT64_MAX-q.journal) return (BrDeviceQuota){0};
    return q;
}

static inline BrDeviceQuota br_device_current(BrDeviceQuota original, BrDeviceQuota extended) {
    if (!original.data && !original.journal) original=(BrDeviceQuota){256LL<<20,256LL<<20};
    if (original.data<extended.data) original.data=extended.data;
    if (original.journal<extended.journal) original.journal=extended.journal;
    return original;
}

// Call with the runtime's quota lock held, even when only reading.
static inline uint32_t br_device_grow(BrDeviceQuota base, BrDeviceQuota *prior,
                                      int64_t data, int64_t journal) {
    if (data<0 || journal<0) return 0x2ee202;
    BrDeviceQuota q=br_device_current(base,*prior);
    if (data>q.data) q.data=data;
    if (journal>q.journal) q.journal=journal;
    if (q.data>INT64_MAX-q.journal) return 0x2ee202;
    *prior=q;
    return 0;
}
