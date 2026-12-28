// SPDX-License-Identifier: MIT
// Old SDK profiles may be unsupported by the running host. Leave its
// configuration alone on failure and remember only what the game requested.
typedef void (*BrPerfSet)(int, int);
typedef int (*BrPerfGet)(int);
static BrPerfSet br_sdk_set;
static BrPerfGet br_sdk_get;
static int br_requested[2];

static void br_request_profile(int mode, int profile) {
    const unsigned family = (unsigned)profile >> 16;
    if ((unsigned)mode > 1 || (family != 1 && family != 2)) {
        if ((unsigned)mode < 2) __atomic_store_n(&br_requested[mode], 0, __ATOMIC_RELEASE);
        __atomic_load_n(&br_sdk_set, __ATOMIC_ACQUIRE)(mode, profile);
        return;
    }
    Result result = apmInitialize();
    if (R_SUCCEEDED(result)) {
        result = apmSetPerformanceConfiguration((ApmPerformanceMode)mode, (u32)profile);
        apmExit();
    }
    __atomic_store_n(&br_requested[mode], R_FAILED(result) ? profile : 0, __ATOMIC_RELEASE);
    static unsigned notices;
    if (R_FAILED(result) && __atomic_fetch_add(&notices, 1, __ATOMIC_RELAXED) < 4)
        nx2_log("[compat] host kept current profile, mode=%u requested=%x result=%x\n",
                (u64)mode, (u64)(u32)profile, (u64)result);
}

static int br_read_profile(int mode) {
    int pending = (unsigned)mode < 2 ? __atomic_load_n(&br_requested[mode], __ATOMIC_ACQUIRE) : 0;
    return pending ? pending : __atomic_load_n(&br_sdk_get, __ATOMIC_ACQUIRE)(mode);
}

static void *br_profile_binding(const char *name) {
    if (!strcmp(name, "_ZN2nn2oe27SetPerformanceConfigurationENS0_15PerformanceModeEi")) {
        BrPerfSet target = (BrPerfSet)nx2_symbol(name);
        if (target) {
            __atomic_store_n(&br_sdk_set, target, __ATOMIC_RELEASE);
            return br_request_profile;
        }
    }
    if (!strcmp(name, "_ZN2nn2oe27GetPerformanceConfigurationENS0_15PerformanceModeE")) {
        BrPerfGet target = (BrPerfGet)nx2_symbol(name);
        if (target) {
            __atomic_store_n(&br_sdk_get, target, __ATOMIC_RELEASE);
            return br_read_profile;
        }
    }
    return NULL;
}
