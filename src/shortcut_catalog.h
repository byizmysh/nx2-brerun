#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IZ_SHORTCUT_ARGUMENT "--brerun-shortcut-v1="
#define BR_HB_REQUEST "hb."
#ifdef IZ_BRERUN_TEST_INSTALL
#define BR_HB_PREFIX "brerun-test-"
#else
#define BR_HB_PREFIX "brerun-"
#endif
#define IZ_SHORTCUT_ID_SIZE 33
#define IZ_SHORTCUT_ICON_BYTES (96u * 96u * 4u)
enum { IZ_SHORTCUT_LIMIT = 64 };
typedef struct {
    char id[IZ_SHORTCUT_ID_SIZE], title[96], version[16], confirmed[16], title_id[17];
    unsigned char platform, available;
    char icon[17], revision[33];
    unsigned char reserved[26];
} IzShortcut;

typedef struct {
    uint64_t generation;
    char provider[16];
    size_t count;
    IzShortcut entries[IZ_SHORTCUT_LIMIT];
} IzShortcuts;

// Optional v1 display data. All fields are bytes, never host pointers or game settings.
typedef struct {
    char magic[8], provider[16], id[33], revision[33], title_id[17];
    unsigned char platform, warning, direct, reserved[2];
    char format[40], size[32], version[40], route[128], accounts[128], mods[200], profile[96];
    char modified[40], snapshot[40], source[512], hint[96], title[128];
    unsigned char checksum[8];
} IzShortcutDetail;

bool iz_shortcut_detail_write(IzShortcutDetail *detail);
void iz_shortcut_detail_remove(const char *id);

enum { IZ_SHORTCUT_MISSING, IZ_SHORTCUT_READY, IZ_SHORTCUT_INVALID };
int iz_shortcuts_read(IzShortcuts *);
bool iz_shortcuts_publish(IzShortcuts *, const char *provider);
bool iz_shortcut_id(const char *);
bool iz_shortcut_valid(const IzShortcut *);
bool iz_shortcut_icon(IzShortcut *, const unsigned char *rgba);
bool iz_shortcut_read_icon(const IzShortcut *, unsigned char rgba[IZ_SHORTCUT_ICON_BYTES]);
IzShortcut *iz_shortcut_find(IzShortcuts *, const char *id);

// Private BreRun preferences. No policy bits are carried in the public catalog.
enum { IZ_PIN_DEFAULT, IZ_PIN_ALWAYS, IZ_PIN_NEVER, IZ_PIN_RULE_LIMIT = 2048 };
typedef struct { char id[IZ_SHORTCUT_ID_SIZE]; unsigned char mode; } IzPinRule;
typedef struct {
    size_t count;
    IzPinRule rules[IZ_PIN_RULE_LIMIT];
} IzPinRules;
int iz_pins_read(IzPinRules *, const IzShortcuts *);
int iz_pin_get(const IzPinRules *, const char *id);
bool iz_pin_set(IzPinRules *, const char *id, int mode);
bool iz_pins_write(const IzPinRules *);
