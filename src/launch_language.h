// SPDX-License-Identifier: GPL-2.0-only
#ifndef IZ_LAUNCH_LANGUAGE_H
#define IZ_LAUNCH_LANGUAGE_H
#include "settings.h"
#ifdef __SWITCH2__
#include <switch.h>
_Static_assert(offsetof(NacpStruct, supported_language_flag) == 0x302c, "NACP language layout");
#endif

// Preserve the native System path unless a known system language needs a fallback.
static inline IzGameLanguage iz_direct_language(IzGameLanguage selected, uint32_t mask) {
    uint64_t system = 0;
#ifdef __SWITCH2__
    if (mask && selected == IZ_LANGUAGE_SYSTEM && R_SUCCEEDED(setInitialize())) {
        u64 code = 0;
        if (R_SUCCEEDED(setGetLanguageCode(&code))) system = code;
        setExit();
    }
#endif
    return iz_supported_language(selected, system, mask);
}
#endif
