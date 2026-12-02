#pragma once
#include <stdio.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void iz_environment_config(FILE *out, const char *path, uint64_t program_id);
#ifdef __cplusplus
}
#endif
