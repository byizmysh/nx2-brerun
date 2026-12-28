#ifndef IZ_NSO_H
#define IZ_NSO_H

#include "launch_error.h"
#include "nup.h"
#include "nx2.h"

#define IZ_WHOLE_CAPACITY 7
#define IZ_EXEFS_BUDGET_ERROR "The game's modules exceed the ExeFS budget. Check ExeFS budget and Loader room."
enum { IZ_NSO_PAGE = 0x1000 };

static inline uint64_t iz_nso_round_pages(uint64_t bytes) {
    return (bytes + IZ_NSO_PAGE - 1) & ~(uint64_t)(IZ_NSO_PAGE - 1);
}

/* upstream 0.7.1: more than one page may be needed for system-call thunks.
 * Keep the same bounded prefix supported by its whole-module mapper. */
static inline uint64_t iz_nso_prefix_bytes(uint32_t calls) {
    const uint64_t end = 0x80 + (uint64_t)calls * 24 + 8;
    return end < 0x100000 ? iz_nso_round_pages(end) : 0;
}

static inline uint64_t iz_nso_mapping_bytes(const Nx2Module *module, const Nx2Image *image) {
    const uint64_t initialized = iz_nso_round_pages(image->image_size);
    return (module->end > initialized ? module->end : initialized) + image->prefix + IZ_NSO_PAGE;
}

typedef struct {
    uint64_t previous, available;
    uint64_t *peak;
    bool fitted;
} IzModuleRoom;
bool iz_nso_prepare_sized(const Nup *, const NupFile *, const char *name, uint64_t budget, uint64_t initialized_limit,
                          Nx2Module *, Nx2Image *, const char **error, IzExefsFailure *, const IzModuleRoom *);
bool iz_nso_prepare(const Nup *, const NupFile *, const char *, uint64_t budget, uint64_t initialized_limit,
                    Nx2Module *, Nx2Image *,
                    const char **error, IzExefsFailure *);
void iz_nso_close(Nx2Image *);

#endif
