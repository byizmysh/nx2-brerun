#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// Parent-before-child order, root at zero. Names remain owned by the caller.
typedef struct {
    const char *name;
    uint32_t parent;
    bool directory;
    uint64_t size, offset;
} IzResourceNode;
typedef struct {
    unsigned char header[512], *tables; // free tables after writing
    uint64_t tables_at, size;
} IzRomfsLayout;
bool iz_romfs_layout(IzResourceNode *entries, size_t count, IzRomfsLayout *layout);
#ifdef __cplusplus
}
#endif
