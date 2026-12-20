// SPDX-License-Identifier: GPL-2.0-only
// Only the load stage can request FastLoad. It throttles the GPU so always
// restore the normal mode before handing control to the game, including
// the error path. Unsupported sessions continue without the request.
static int br_load_program(void) {
    if (!iz_direct_boost) return nx2_load();
    const Result request = appletSetCpuBoostMode(ApmCpuBoostMode_FastLoad);
    if (R_FAILED(request)) {
        nx2_log("[performance] Load boost unavailable (%x). Continuing normally.\n",(u64)request);
        return nx2_load();
    }
    const int result = nx2_load();
    Result reset = appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
    if (R_FAILED(reset)) reset=appletCancelCpuBoostMode();
    if (R_FAILED(reset)) {
        nx2_log("[performance] Could not restore normal performance (%x).\n",(u64)reset);
        nx2_crash("Could not end the temporary load boost. Turn off CPU boost and retry.");
        return 1;
    }
    return result;
}
