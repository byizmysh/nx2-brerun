#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char text[8193];  // maximum input consumed by the nx2.ini reader plus NUL
    size_t size;
    unsigned dirs;
    const char *fallback;
} IzRomfsPaths;

void iz_paths_init(IzRomfsPaths *plan, uint64_t attempt);
void iz_paths_image(IzRomfsPaths *plan, const char *image, const char *layer, bool replace);
bool iz_paths_directory(void *plan, const char *path, bool flat_mods);
uint64_t iz_paths_fingerprint(const void *data, size_t size);
bool iz_paths_temp_available(uint64_t fingerprint);
bool iz_paths_install(const IzRomfsPaths *plan, const char *title_directory, uint64_t fingerprint);
bool iz_paths_cleanup(const char *title_directory, uint64_t fingerprint);

#ifdef __cplusplus
}
#endif
