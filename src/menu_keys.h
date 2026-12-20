// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Values are stored in library.cfg. Keep existing codes stable.
// Zero preserves any manual configuration in the Switch 1 engine.
enum { BR_KEYS_DEFAULT, BR_KEYS_HOLD, BR_KEYS_TRIGGERS, BR_KEYS_STICK, BR_KEYS_BOTH,
       BR_KEYS_PLUS, BR_KEYS_COUNT };
enum { BR_KEYS_PAIR=(1u<<10)|(1u<<11), BR_KEYS_Z=(1u<<8)|(1u<<9)|(1u<<15),
       BR_KEYS_L=(1u<<6)|(1u<<13)|(1u<<5) };

static inline const char *br_keys_label(unsigned n) {
    static const char *const labels[]={"Press + and - together (default)", "Hold + and - for 1 second",
        "ZL + ZR + Down", "L + Up + Right Stick click", "+ and -  or  L + Up + Right Stick click", "Press + and - only"};
    return labels[n<BR_KEYS_COUNT?n:0];
}

static inline const char *br_keys_config(unsigned n) {
    static const char *const options[]={"", "plus+minus/1", "zl+zr+down/0", "l+up+rstick/0",
                                       "plus+minus/0,l+up+rstick/0", "plus+minus/0"};
    return options[n<BR_KEYS_COUNT?n:0];
}

static inline unsigned br_keys_pair(unsigned n) {
    return n!=BR_KEYS_TRIGGERS && n!=BR_KEYS_STICK;
}
static inline unsigned br_keys_mask(unsigned n) {
    return n==BR_KEYS_TRIGGERS ? BR_KEYS_Z : n==BR_KEYS_STICK ? BR_KEYS_L :
           n==BR_KEYS_BOTH ? BR_KEYS_PAIR|BR_KEYS_L : BR_KEYS_PAIR;
}
static inline unsigned br_keys_combo(unsigned n, uint64_t keys) {
    return ((n==BR_KEYS_STICK || n==BR_KEYS_BOTH) && (keys&BR_KEYS_L)==BR_KEYS_L) ||
           (n==BR_KEYS_TRIGGERS && (keys&BR_KEYS_Z)==BR_KEYS_Z) ||
           (br_keys_pair(n) && (keys&BR_KEYS_PAIR)==BR_KEYS_PAIR);
}
