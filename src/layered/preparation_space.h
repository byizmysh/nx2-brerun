#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { IZ_SPACE_UNKNOWN, IZ_SPACE_ESTIMATE, IZ_SPACE_LIMIT } IzSpaceKind;
typedef struct { uint64_t bytes; IzSpaceKind kind; } IzSpaceAmount;
typedef struct {
    IzSpaceAmount imported, prepared, mods, saves, temporary, total;
} IzPreparationSpace;
typedef enum { IZ_SPACE_NO_WARNING, IZ_SPACE_MAY_EXCEED, IZ_SPACE_SHORT } IzSpaceWarning;

#ifdef __cplusplus
extern "C" {
#endif
IzSpaceAmount iz_space_total(const IzPreparationSpace *plan);
uint64_t iz_space_shortfall(const IzPreparationSpace *plan, uint64_t step, uint64_t available);
IzSpaceWarning iz_space_warning(const IzPreparationSpace *plan, uint64_t step, uint64_t available, bool known);
IzSpaceAmount iz_space_first_kit(uint64_t imported, uint64_t exefs);
uint64_t iz_space_after_replacement(uint64_t available, uint64_t reclaim);
IzSpaceAmount iz_space_slot_files(const char *data, unsigned slot);
IzSpaceAmount iz_space_mod_files(const char *data, bool skip);
#ifdef __cplusplus
}
#endif
