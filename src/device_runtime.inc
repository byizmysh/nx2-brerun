// SPDX-License-Identifier: GPL-2.0-only
// One instance per Direct engine, no console or account identifiers.
#include "device_quota.h"
static BrDeviceQuota br_device_extension;
static unsigned br_device_lock;

static u32 br_device_size(s64 *data,s64 *journal) {
    if (!BR_SLOT_ACTIVE() || (!data && !journal)) return 0x2ee202;
    if (!br_save_lock(&br_device_lock)) return 0x2ee202;
    BrDeviceQuota q=br_device_current(BR_SLOT_QUOTA,br_device_extension);
    br_save_unlock(&br_device_lock);
    if (data) *data=q.data;
    if (journal) *journal=q.journal;
    return 0;
}

static u32 br_device_extend(s64 data,s64 journal) {
    if (!BR_SLOT_ACTIVE()) return 0x2ee202;
    if (!br_save_lock(&br_device_lock)) return 0x2ee202;
    u32 result=br_device_grow(BR_SLOT_QUOTA,&br_device_extension,data,journal);
    br_save_unlock(&br_device_lock);
    return result;
}

static void *br_device_binding(const char *name) {
    if (!strcmp(name,"_ZN2nn2fs20ExtendDeviceSaveDataEll")) return br_device_extend;
    if (!strcmp(name,"_ZN2nn2fs21GetDeviceSaveDataSizeEPlS1_")) return br_device_size;
    return NULL;
}
#undef BR_SLOT_ACTIVE
#undef BR_SLOT_QUOTA
