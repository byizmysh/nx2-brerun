// SPDX-License-Identifier: GPL-2.0-only
#pragma once

// Persisted IDs. The classic palette keeps existing installations unchanged.
enum { BR_CLASSIC, BR_LAGOON, BR_DUSK, BR_CONTRAST, BR_THEME_COUNT };
typedef struct {
    const char *name;
    unsigned top, background, panel, panel_end, card, detail_end, control;
    unsigned outline, text, muted, accent, active, pill, action;
    unsigned tile_end, alternate, format;
} BrLibraryTheme;

static const BrLibraryTheme br_themes[BR_THEME_COUNT] = {
    [BR_CLASSIC] = {
        "Classic", 0x151e30, 0x0d1421, 0x131d30, 0x111a2a, 0x1b2940, 0x131c2d, 0x242e42,
        0x34445c, 0xf4f7fc, 0xb1bed1, 0x8ce8d7, 0x294357, 0x214942, 0x20443f,
        0x141b2e, 0x172136, 0x182438
    },
    [BR_LAGOON] = {
        "Lagoon", 0x113037, 0x07191e, 0x10272e, 0x0a2026, 0x18363c, 0x0c2229, 0x233d44,
        0x42636a, 0xf2fbfb, 0xb5ced2, 0x8bedcf, 0x235056, 0x174c43, 0x1a4a42,
        0x0d2429, 0x142f35, 0x10292f
    },
    [BR_DUSK] = {
        "Dusk", 0x2a233e, 0x120f20, 0x201c33, 0x191528, 0x302a48, 0x221c34, 0x39314e,
        0x5d5379, 0xfcf8ff, 0xcac0da, 0xe1bfff, 0x493760, 0x4f3560, 0x462e59,
        0x211932, 0x27223d, 0x241e36
    },
    [BR_CONTRAST] = {
        "High contrast", 0x030507, 0x000000, 0x080b10, 0x050608, 0x141a20, 0x080b0f, 0x1e2831,
        0x71879a, 0xffffff, 0xe1ebf5, 0x97eaff, 0x153b51, 0x153649, 0x103044,
        0x080c10, 0x10151c, 0x080f15
    }
};

static inline const BrLibraryTheme *br_library_theme(unsigned theme) {
    return &br_themes[theme < BR_THEME_COUNT ? theme : BR_CLASSIC];
}
