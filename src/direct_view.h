// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct IzDirectView IzDirectView;
// NULL denotes the original RomFS. Other paths belong to the immutable view.
typedef bool (*IzViewRead)(void *ctx, const char *path, uint64_t at, void *to, size_t length);
IzDirectView *iz_direct_view_open(const char *data, uint64_t bytes, IzViewRead read, void *ctx,
                                  uint64_t *size, char *error, size_t capacity);
bool iz_direct_view_read(const IzDirectView *view, uint64_t at, void *to, size_t length);
void iz_direct_view_close(IzDirectView *view);
#ifdef __cplusplus
}
#endif
