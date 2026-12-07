#pragma once
#include <string.h>

// A one-bucket RomFS with its root directory and no files, in little endian.
static inline void write_empty_romfs(unsigned char image[112]) {
    const unsigned char header[80] = {
        [0] = 80, [8] = 80, [16] = 4, [24] = 84, [32] = 24,
        [40] = 108, [48] = 4, [56] = 112, [72] = 112
    };
    memcpy(image, header, sizeof header);
    memset(image + 80, 0, 32);
    memset(image + 88, 0xff, 16);  // no sibling, children or next hash entry
    memset(image + 108, 0xff, 4);  // empty file bucket
}
