#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "upstream/lfs_run.h"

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
