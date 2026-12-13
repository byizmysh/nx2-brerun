#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "upstream/lfs_run.h"

// For diagnostics only. A verified Edition can have a 01 HOME ID and
// a 04 program. Require every other bit, including the program index.
static inline bool iz_native_program_pair(uint64_t donor, uint64_t program) {
    return (program >> 56) == 4 &&
        (donor == program || (donor ^ program) == UINT64_C(0x0500000000000000));
}

typedef struct {
    uint32_t hook_result, resume_result;
    uint64_t process_id, program_id;
    uint32_t observed, resumed, stage, overlay_result, files, published, route;
} IzHostLaunchEvent;

typedef struct {
    uint64_t hen_process;
    uint32_t protocol;
    bool valid;
    IzHostLaunchEvent event;
} IzLaunchObservation;

void iz_read_launch_observation(IzLaunchObservation *out);
// A time-correlated code, a coverage note without a code, or a failed query.
enum { IZ_REPORT_CODE = 1, IZ_REPORT_COVERAGE = 2 };
int iz_read_startup_fault(char *text, size_t room, int64_t first, int64_t last);
/* Positive evidence that an application other than BreRun is still registered.
 * Zero does not establish that an earlier process has exited. */
uint64_t iz_other_running_program(void);
// Adds a read-only follow-up for the game process sampled during this request.
bool iz_observe_return(const char *report, uint64_t game, uint64_t viewer_pid,
                       const IzLaunchObservation *now, char *note, size_t room);
const char *iz_match_launch_observation(uint64_t expected, const IzLaunchObservation *before,
                                        const IzLaunchObservation *after);
bool iz_write_launch_observation(const LfsGame *game, const LfsPreview *preview, uint64_t program,
                                 const IzLaunchObservation *before, const IzLaunchObservation *after,
                                 const char *request_state, const char *mod_request, bool allow_host_evidence);
#define IZ_LAST_LAUNCH_LOG "last-layered-launch.txt"
#define IZ_LAUNCH_READY "Prepared to request launch."
