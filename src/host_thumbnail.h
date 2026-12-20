// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// The picture displayed by the system belongs to the host, never to the
// title running inside Direct. Leave all other account operations alone.
static inline int br_picture_service(const char *name) {
    return name && name[0]=='a' && name[1]=='c' && name[2]=='c' && name[3]==':' &&
        ((name[4]=='u' && (name[5]=='0' || name[5]=='1')) ||
         (name[4]=='s' && name[5]=='u')) && name[6]==0;
}

static inline uint32_t br_picture_word(const uint8_t *p) {
    uint32_t n;
    memcpy(&n,p,sizeof n);
    return n;
}

// Handle only StoreSaveDataThumbnail and ClearSaveDataThumbnail. Avoid a
// string search across the whole command buffer: unused bytes can contain
// a previous request. No image bytes or user identifiers are read or logged.
static inline int br_keep_host_picture(const char *service, uint8_t *buf, size_t capacity) {
    if (!br_picture_service(service) || !buf || capacity<8 || capacity>256) return 0;
    uint32_t h=br_picture_word(buf), desc=br_picture_word(buf+4);
    if ((h&65535)!=4 && (h&65535)!=6) return 0;
    size_t off=8;
    if (desc>>31) {
        if (capacity<12) return 0;
        uint32_t special=br_picture_word(buf+8);
        off+=4+8*(special&1)+4*((special>>1)&15)+4*((special>>5)&15);
    }
    off+=8*((h>>16)&15)+12*(((h>>20)&15)+((h>>24)&15)+(h>>28));
    size_t end=off+4*(desc&1023);
    off=(off+15)&~(size_t)15;
    if (end>capacity || off+16>end) return 0;
    const int domain=buf[off]==1;
    if (domain) {
        size_t bytes=br_picture_word(buf+off)>>16;
        off+=16;
        if (bytes<16 || off+bytes>end) return 0;
    }
    if (memcmp(buf+off,"SFCI",4)) return 0;
    uint32_t cmd=br_picture_word(buf+off+8);
    if (cmd!=110 && cmd!=111) return 0;
    size_t reply=domain ? 32 : 16;
    if (reply+24>capacity) return 0;
    memset(buf,0,capacity);
    buf[4]=(uint8_t)(reply/4+4);
    memcpy(buf+reply,"SFCO",4);
    return 1;
}
