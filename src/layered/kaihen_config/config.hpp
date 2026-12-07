// SPDX-License-Identifier: GPL-2.0-only
// kaiHEN's settings, from sdmc:/kaihen/config/kaihen.ini, an INI file in the
// manner of Atmosphère's configuration files. The defaults are here: a
// missing file, section or key keeps them, and so does a value that does not
// parse. hen/README.md lists the settings.
#pragma once

#include <stddef.h>
#include <stdint.h>
using u64 = uint64_t;
using u32 = uint32_t;

/// The configuration file, from the SD card's root.
constexpr char KaihenConfigPath[] = "/kaihen/config/kaihen.ini";
/// The most of the file that HEN reads.
constexpr size_t KaihenConfigMaxSize = 0x4000;

/// The buttons of [hbloader] override_key. They have libnx's HidNpadButton
/// values, which config_file.cpp checks; this header does not include the
/// HID header, so the host tests can use it.
enum KaihenButton : u64 {
    KaihenButton_A = (UINT64_C(1) << 0),
    KaihenButton_B = (UINT64_C(1) << 1),
    KaihenButton_X = (UINT64_C(1) << 2),
    KaihenButton_Y = (UINT64_C(1) << 3),
    KaihenButton_StickL = (UINT64_C(1) << 4),
    KaihenButton_StickR = (UINT64_C(1) << 5),
    KaihenButton_L = (UINT64_C(1) << 6),
    KaihenButton_R = (UINT64_C(1) << 7),
    KaihenButton_ZL = (UINT64_C(1) << 8),
    KaihenButton_ZR = (UINT64_C(1) << 9),
    KaihenButton_Plus = (UINT64_C(1) << 10),
    KaihenButton_Minus = (UINT64_C(1) << 11),
    KaihenButton_Left = (UINT64_C(1) << 12),
    KaihenButton_Up = (UINT64_C(1) << 13),
    KaihenButton_Right = (UINT64_C(1) << 14),
    KaihenButton_Down = (UINT64_C(1) << 15),
};

/// The most [game.<program ID>] sections that HEN keeps.
constexpr size_t KaihenMaxGameSections = 64;

/// A game's own section, [game.<program ID in hex>], whose keys override the
/// global ones for that game.
struct KaihenGameSettings {
    u64 program_id;
    /// attach: whether the section sets it, and its value.
    bool has_attach;
    bool attach;
};

struct KaihenConfig {
    /// [layeredfs] enabled: whether HEN installs LayeredFS.
    bool layeredfs_enabled = true;
    /// [modules] attach: whether LayeredFS adds kaiHEN's attach module to
    /// Switch 2 games. Off by default: it changes every game's code, and only
    /// a plugin that reaches the running game needs it. A game's section can
    /// override it.
    bool modules_attach = false;
    KaihenGameSettings games[KaihenMaxGameSections] = {};
    size_t game_count = 0;
    /// [hbloader] override_key: the button that, held at a game's launch,
    /// opens hbmenu. One HidNpadButton.
    u64 hbloader_override_button = KaihenButton_R;
};

/// What parseKaihenConfig found that it did not use.
struct KaihenConfigProblems {
    /// Lines that are neither a section, a key = value pair nor a comment.
    u32 malformed_lines = 0;
    /// Known keys whose value does not parse; they keep their defaults.
    u32 invalid_values = 0;
    /// Game sections whose program ID does not parse, or beyond
    /// KaihenMaxGameSections; their keys are ignored.
    u32 ignored_game_sections = 0;
};

/**
 * @brief Applies the settings of an INI text over @p config. Sections and
 *        keys are case-sensitive, as in Atmosphère's files; lines that start
 *        with ';' or '#' are comments, and so is the rest of a line after a
 *        ';' that follows a space. Unknown sections and keys are ignored.
 */
void parseKaihenConfig(const char* text, size_t size, KaihenConfig* config,
                       KaihenConfigProblems* problems);
