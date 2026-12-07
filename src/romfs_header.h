#ifndef IZ_ROMFS_HEADER_H
#define IZ_ROMFS_HEADER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
bool romfs_image_fits(const unsigned char header[80], uint64_t size);
#ifdef __cplusplus
}
#endif
#endif
