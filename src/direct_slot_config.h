// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* Shared by the launcher and the runtime's read-only, cross-title save route.
 * Stream the whole file: settings transactions append the last assignment. */
typedef struct {
    unsigned slot;
    size_t length;
    // Structural damage is sticky across records. A later slot assignment
    // cannot repair a lost line boundary or a NUL in another setting.
    bool damaged;
    char line[512];
} IzDirectSlotConfig;
static inline bool iz_slot_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }
static inline void iz_direct_slot_config_line(IzDirectSlotConfig *p) {
    if (p->damaged) return;
    p->line[p->length] = 0;
    const char *s = p->line;
    while (iz_slot_space(*s)) ++s;
    if (strncmp(s, "direct_slot", 11)) return;
    s += 11;
    if (!*s) { p->slot = 0; return; }
    if (*s != '=' && !iz_slot_space(*s)) return;
    while (iz_slot_space(*s)) ++s;
    if (*s++ != '=') { p->slot = 0; return; }
    while (iz_slot_space(*s)) ++s;
    unsigned slot = *s >= '1' && *s <= '9' ? (unsigned)(*s++ - '0') : 0;
    while (iz_slot_space(*s)) ++s;
    p->slot = slot && (!*s || *s == '#') ? slot : 0;
}
static inline void iz_direct_slot_config_feed(IzDirectSlotConfig *p, const char *data, size_t size) {
    if (p->damaged) return;
    for (size_t i = 0; i < size; ++i) {
        if (data[i] == '\n') {
            iz_direct_slot_config_line(p);
            p->length = 0;
        } else if (!data[i] || p->length + 1 >= sizeof p->line) { p->damaged = true; return; }
        else p->line[p->length++] = data[i];
    }
}
static inline unsigned iz_direct_slot_config_finish(IzDirectSlotConfig *p) {
    if (p->damaged) return 0;
    if (p->length) iz_direct_slot_config_line(p);
    return p->slot;
}
