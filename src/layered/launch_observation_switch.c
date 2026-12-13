#include "launch_observation.h"
#include <kaihen.h>
#include <string.h>

#include "startup_reports.inc"

// The read-only status command was introduced with LayeredFS. Older build
// SDKs can call the published wire layout from protocol 14.
_Static_assert(sizeof(IzHostLaunchEvent) == 56, "kaiHEN launch status ABI");
void iz_read_launch_observation(IzLaunchObservation *out) {
    memset(out,0,sizeof *out);
    Service ro, hen;
    if (R_FAILED(kaihenGetRoSession(&ro)) || R_FAILED(kaihenOpenHomebrewSession(&ro,&hen))) return;
    HenStatus status = {0};
    if (R_SUCCEEDED(henGetStatus(&hen,&status)) && status.protocol_version >= 14 &&
        R_SUCCEEDED(serviceDispatchOut(&hen,25,out->event))) {
        out->hen_process = status.process_id;
        out->protocol = status.protocol_version;
        out->valid = true;
    }
    serviceClose(&hen);
}

uint64_t iz_other_running_program(void) {
    u64 self = 0, application = 0, rechecked = 0, program = 0;
    if (R_FAILED(svcGetProcessId(&self, CUR_PROCESS_HANDLE)) || !self || R_FAILED(pmdmntInitialize()))
        return 0;

    // This is the registered application, including one suspended at HOME.
    // The last LayeredFS launch event can outlive that process.
    const bool known = R_SUCCEEDED(pmdmntGetApplicationProcessId(&application)) && application &&
        application != self && R_SUCCEEDED(pmdmntGetProgramId(&program, application)) && program &&
        R_SUCCEEDED(pmdmntGetApplicationProcessId(&rechecked)) && rechecked == application;
    pmdmntExit();
    return known ? program : 0;
}
