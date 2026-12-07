#ifndef IZ_DIRECT_METADATA_H
#define IZ_DIRECT_METADATA_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t resource_bytes, stack_bytes, gpu_bytes;
    uint64_t save_bytes, journal_bytes;
    bool resource_known, stack_known, gpu_known;
    int flags, aspace;  // -1 when absent
    char services[1024];
} IzDirectRequirements;

// Reads the optional named records of nx2-layered's direct.txt, including older partial manifests.
void iz_read_direct_requirements(FILE *file, IzDirectRequirements *out);

#ifdef __cplusplus
}
#endif
#endif
