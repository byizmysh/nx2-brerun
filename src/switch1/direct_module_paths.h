// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "../install_layout.h"

// Only a small selector crosses the handoff. Never accept a user-supplied
// module path or combine files from different installations.
enum { BR_KAIHEN, BR_IZ2S, BR_SHARED, BR_KAIHEN_LOCAL, BR_IZ2S_LOCAL, BR_MODULE_ROOTS };
static inline const char *br_module_root(unsigned index) {
    static const char *const paths[BR_MODULE_ROOTS] = {
        KAIHEN_APP_ROOT "/compat", IZ2S_APP_ROOT "/compat", IZ_SHARED_DATA "/compat",
        KAIHEN_APP_ROOT "/.runtime/compat", IZ2S_APP_ROOT "/.runtime/compat"
    };
    return index < BR_MODULE_ROOTS ? paths[index] : NULL;
}
