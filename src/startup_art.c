// SPDX-License-Identifier: GPL-2.0-only
#include "startup_art.h"
#include <stdio.h>
#include <stdlib.h>
// Reuse the image decoder linked by cover.c. Never change its thumbnail rules.
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_DDS
#define STBI_NO_PVR
#define STBI_NO_PKM
#define STBI_NO_QOI
#define STBI_NO_EXT
#define STBI_MAX_DIMENSIONS 2048
#include <stb_image.h>

static bool valid_screen(int width, int height) {
    return width >= 320 && width <= 1920 && height >= 180 && height <= 1080 &&
           height * 16 == width * 9;
}

bool br_read_startup_art(Cover *cover, const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    const long size = fseek(file, 0, SEEK_END) ? 0 : ftell(file);
    unsigned char *data = size > 0 && size <= COVER_BYTES_LIMIT ? malloc((size_t)size) : NULL;
    const bool read = data && !fseek(file, 0, SEEK_SET) &&
        fread(data, 1, (size_t)size, file) == (size_t)size && !ferror(file);
    int w, h, channels;
    unsigned char *pixels = NULL;
    if (!fclose(file) && read && stbi_info_from_memory(data, (int)size, &w, &h, &channels) && valid_screen(w, h))
        pixels = stbi_load_from_memory(data, (int)size, &w, &h, &channels, 4);
    free(data);
    if (!pixels) return false;
    if (!valid_screen(w, h)) {
        stbi_image_free(pixels);
        return false;
    }
    cover_clear(cover);
    *cover = (Cover){pixels, w, h};
    return true;
}
