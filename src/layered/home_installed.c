// SPDX-License-Identifier: GPL-2.0-or-later
#include "home_resources.h"
#include <switch.h>

bool iz_home_installed(uint64_t title, uint64_t program) {
    if (R_FAILED(nsInitialize())) return false;
    bool found = false;
    for (s32 offset = 0; offset < 16384 && !found;) {
        NsApplicationRecord entries[32];
        s32 count = 0;
        if (R_FAILED(nsListApplicationRecord(entries, 32, offset, &count)) || count <= 0 || count > 32) break;
        for (s32 i = 0; i < count; ++i) {
            const uint64_t id = entries[i].application_id & ~UINT64_C(0xfff);
            if (id == (title & ~UINT64_C(0xfff)) || id == program) found = true;
        }
        offset += count;
    }
    nsExit();
    return found;
}
