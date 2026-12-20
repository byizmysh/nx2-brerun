// SPDX-License-Identifier: GPL-2.0-only
// SD saves are ordinary files. Keep SDK bookkeeping local to this run and
// profile. The logical size is not a reservation or a free-space estimate.
typedef struct {
    unsigned char uid[16];
    s64 data, journal;
    bool valid;
} IzSaveQuota;
static IzSaveQuota iz_quota[8];
static unsigned iz_quota_mutex;

static u32 iz_sd_capacity(s64 *data, s64 *journal, const void *uid, bool grow) {
    if (!uid || !data || !journal || !iz_has_sd_cache_storage()) return 0x2ee202;
    if (grow && (*data < 0 || *journal < 0 || *data > INT64_MAX - *journal)) return 0x2ee202;
    if (!br_save_lock(&iz_quota_mutex)) return 0x2ee202;
    IzSaveQuota *free_slot = NULL, *found = NULL;
    for (unsigned i = 0; i < sizeof iz_quota / sizeof *iz_quota; i++) {
        IzSaveQuota *q = &iz_quota[i];
        if (!q->valid) free_slot = q;
        else if (!memcmp(uid, q->uid, sizeof q->uid)) { found = q; break; }
    }
    const s64 fallback = 256LL << 20;
    s64 old_data = found ? found->data : iz_direct_capacity.data ? iz_direct_capacity.data : fallback;
    s64 old_journal = found ? found->journal : iz_direct_capacity.journal ? iz_direct_capacity.journal : fallback;
    u32 result = 0;
    if (!grow) {
        *data = old_data;
        *journal = old_journal;
    } else if (found || free_slot) {
        if ((*data > old_data ? *data : old_data) > INT64_MAX - (*journal > old_journal ? *journal : old_journal)) {
            br_save_unlock(&iz_quota_mutex);
            return 0x2ee202;
        }
        IzSaveQuota *q = found ? found : free_slot;
        memcpy(q->uid, uid, sizeof q->uid);
        q->data = *data > old_data ? *data : old_data;
        q->journal = *journal > old_journal ? *journal : old_journal;
        q->valid = true;
    } else result = 0x2ee202;
    br_save_unlock(&iz_quota_mutex);
    return result;
}

static u32 iz_sd_size(s64 *data, s64 *journal, const void *uid) {
    return iz_sd_capacity(data, journal, uid, false);
}

static u32 iz_sd_extend(const void *uid, s64 data, s64 journal) {
    return iz_sd_capacity(&data, &journal, uid, true);
}

#define BR_SLOT_ACTIVE iz_has_sd_cache_storage
#define BR_SLOT_QUOTA iz_direct_capacity.device
#include "device_runtime.inc"

static void *iz_sd_size_binding(const char *name) {
    if (!iz_has_sd_cache_storage()) return NULL;
    if (!strcmp(name, "_ZN2nn2fs15GetSaveDataSizeEPlS1_RKNS_7account3UidE")) return iz_sd_size;
    if (!strcmp(name, "_ZN2nn2fs14ExtendSaveDataERKNS_7account3UidEll")) return iz_sd_extend;
    return br_device_binding(name);
}
