// SPDX-License-Identifier: GPL-2.0-only
// Some SD drivers split a successful read. Only a zero count denotes EOF.
#include <stdint.h>
typedef u32 (*IzSdkRead)(u64 *, u64, s64, void *, u64);
static IzSdkRead iz_sdk_read;

static u32 iz_direct_read(u64 *actual, u64 file, s64 position, void *dest, u64 length) {
    IzSdkRead read_fn = __atomic_load_n(&iz_sdk_read, __ATOMIC_ACQUIRE);
    if (!iz_has_sd_cache_storage() || !actual || !dest || !length || position < 0)
        return read_fn(actual, file, position, dest, length);
    *actual = 0;
    if (length > (u64)(INT64_MAX - position) || length > UINTPTR_MAX - (uintptr_t)dest)
        return 0x2ee202;
    unsigned char *cursor = dest;
    do {
        u64 bytes = 0;
        u32 status = read_fn(&bytes, file, position, cursor, length);
        if (status || !bytes) return status;
        if (bytes > length) return 0x2ee202;
        *actual += bytes;
        cursor += bytes;
        position += (s64)bytes;
        length -= bytes;
    } while (length);
    return 0;
}

static void *iz_direct_read_binding(const char *name) {
    if (strcmp(name, "_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm")) return NULL;
    IzSdkRead sdk = (IzSdkRead)nx2_symbol(name);
    if (!sdk || sdk == iz_direct_read) return NULL;
    __atomic_store_n(&iz_sdk_read, sdk, __ATOMIC_RELEASE);
    return iz_direct_read;
}
