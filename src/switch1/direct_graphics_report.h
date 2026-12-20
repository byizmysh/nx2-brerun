// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>

void nx2_log(const char *fmt, ...);

// Diagnostic queries only. Never change the builder, retry an allocation, or
// substitute a successful result. Resolve optional getters through the driver.
static inline void br_report_graphics_pool(void *(*get)(void *, const char *),
                                          void *device, const void *builder) {
    static unsigned reports;
    if (__atomic_fetch_add(&reports, 1, __ATOMIC_RELAXED) >= 3) return;
    if (!get || !device || !builder) {
        nx2_log("[direct] failed pool: builder getters unavailable\n");
        return;
    }
    const void *(*memory)(const void *) = (const void *(*)(const void *))get(device, "nvnMemoryPoolBuilderGetMemory");
    size_t (*size)(const void *) = (size_t (*)(const void *))get(device, "nvnMemoryPoolBuilderGetSize");
    int (*flags)(const void *) = (int (*)(const void *))get(device, "nvnMemoryPoolBuilderGetFlags");
    if (size) nx2_log("[direct] failed pool: requested bytes %u\n", (uint64_t)size(builder));
    if (flags) nx2_log("[direct] failed pool: flags %x\n", (uint64_t)(uint32_t)flags(builder));
    if (memory) {
        const uintptr_t storage = (uintptr_t)memory(builder);
        nx2_log("[direct] failed pool: storage present %u, offset within 4 KiB %u\n",
                (uint64_t)(storage != 0), (uint64_t)(storage & 4095));
    }
    if (!memory || !size || !flags)
        nx2_log("[direct] failed pool: one or more builder getters unavailable\n");
}

void br_note_graphics_refusal(uint64_t first, uint64_t last);

// The upstream success trace stops after eight requests. Failures need their
// own limit, otherwise later refusals disappear from the diagnostic record.
static inline void br_report_graphics_request(uint64_t first, uint64_t last, uint32_t kind,
                                             const uint32_t kernel[2], const uint32_t service[2],
                                             const uint32_t reply[2]) {
    // Both service calls must have refused this range. Record every such
    // refusal even when the startup trace has reached its independent cap.
    if (!kernel[0] && !kernel[1] && reply[0] == 0x75 && reply[1] == 0x75 &&
        service[0] == 0x200f3 && service[1] == 0x200f3 && first && last >= first)
        br_note_graphics_refusal(first, last);
    static unsigned reports;
    if (__atomic_fetch_add(&reports, 1, __ATOMIC_RELAXED) >= 4) return;
    nx2_log("[direct] failed GPU memory request: range %x..%x, kind %x\n",
            first, last, (uint64_t)kind);
    nx2_log("[direct] GPU memory attempt 1: kernel %x, service %x, reply %x; attempt 2: kernel %x, service %x, reply %x\n",
            (uint64_t)kernel[0], (uint64_t)service[0], (uint64_t)reply[0],
            (uint64_t)kernel[1], (uint64_t)service[1], (uint64_t)reply[1]);
}
