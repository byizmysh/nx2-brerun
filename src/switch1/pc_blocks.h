// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <errno.h>
#include <string.h>

// The serialized PC worker owns this page-aligned block. Game audio buffers
// may be mapped by another subsystem and are not socket receive buffers.
// Never expose an incomplete wire block to a caller, even during disconnect.
static int br_receive_block(void *destination, size_t bytes) {
    static unsigned char block[PIECE] __attribute__((aligned(4096)));
    if (!destination || bytes>sizeof block) return -1;
    size_t cursor=0;
    unsigned retries=0;
    while (cursor<bytes) {
        ssize_t got=recv(sock,block+cursor,bytes-cursor,0);
        if (got<0 && errno==EINTR && retries++<8) continue;
        if (got<=0 || (size_t)got>bytes-cursor) return -1;
        cursor+=(size_t)got;
        retries=0;
    }
    memcpy(destination,block,bytes);
    return 0;
}
