// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

// The same one-launch --profile= format as Switch 2 Direct. A game that
// manages its own user never receives a launch UID. Do not persist or log it.
static inline bool br_append_profile(char *args, size_t room, const uint64_t uid[2]) {
    const size_t n = strlen(args);
    if (n >= room || (uid && !(uid[0] | uid[1]))) return false;
    int m = uid ? snprintf(args+n,room-n," --profile=%016llx%016llx",
                            (unsigned long long)uid[0],(unsigned long long)uid[1])
                : snprintf(args+n,room-n," --profile=game");
    return m>0 && (size_t)m<room-n;
}

static inline bool br_read_profile(int argc, char **argv, uint64_t uid[2]) {
    const char *value = NULL;
    uid[0] = uid[1] = 0;
    for (int i=2; i<argc; ++i) {
        if (strncmp(argv[i],"--profile=",10)) continue;
        if (value) return false;
        value = argv[i]+10;
    }
    if (!value) return false;
    if (!strcmp(value,"game")) return true;
    if (strlen(value)!=32) return false;
    uint64_t decoded[2] = {0};
    for (unsigned i=0; i<32; ++i) {
        const char c=value[i];
        unsigned digit;
        if (c>='0' && c<='9') digit=c-'0';
        else if (c>='a' && c<='f') digit=10+c-'a';
        else return false;
        decoded[i/16]=(decoded[i/16]<<4)|digit;
    }
    if (!(decoded[0] | decoded[1])) return false;
    memcpy(uid,decoded,sizeof decoded);
    return true;
}
