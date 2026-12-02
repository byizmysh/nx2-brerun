#pragma once
#include "storage_verify.h"
#ifdef __cplusplus
extern "C" {
#endif

bool iz_storage_cleanup_pending(const char *prepared, uint64_t title);
bool iz_storage_cleanup_previous(const char *root, const char *folder, IzStorageProgress progress, void *context);
void iz_storage_cleanup(const char *imported, const char *prepared, uint64_t title, bool undo,
                        IzStorageProgress progress, void *context, IzKitCheck *result);

#ifdef __cplusplus
}
#endif
