#ifndef IZ_STORAGE_VERIFY_H
#define IZ_STORAGE_VERIFY_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef bool (*IzStorageProgress)(void *context, uint64_t bytes);
typedef struct {
    bool verified, borrowed;
    uint64_t checked;
    char message[160];
} IzKitCheck;

// In-memory only. Take immediately after the importer completes its full readback.
uint64_t iz_storage_fresh_image(const char *imported, uint64_t title, uint64_t size);
void iz_storage_verify_staged(const char *imported, const char *prepared, uint64_t title, uint64_t fresh,
                              IzStorageProgress progress,
                              void *context, IzKitCheck *result);
void iz_storage_verify_kit(const char *imported, const char *prepared, uint64_t title,
                           IzStorageProgress progress, void *context, IzKitCheck *result);
#ifdef __cplusplus
}
#endif
#endif
