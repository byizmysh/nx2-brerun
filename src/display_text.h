// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stddef.h>
#include <string.h>

// UI strings only. File operations must reject a path that does not fit.
static inline size_t br_display_copy_n(char *out,size_t room,const char *in,size_t bytes) {
    if (!room) return 0;
    size_t n=0;
    while (n<bytes && n<room-1 && in[n]) ++n;
    if (n && n<bytes && in[n]) {
        while (n && ((unsigned char)in[n]&0xc0)==0x80) --n;
    }
    memmove(out,in,n);
    out[n]=0;
    return n;
}
static inline size_t br_display_copy(char *out,size_t room,const char *in) {
    return br_display_copy_n(out,room,in,(size_t)-1);
}
