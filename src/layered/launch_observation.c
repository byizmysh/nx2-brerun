#include "launch_observation.h"
#include "modsets.h"
#include "../settings.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

const char *iz_match_launch_observation(uint64_t program, const IzLaunchObservation *before,
                                        const IzLaunchObservation *after) {
    if (!before || !after || !before->valid || !after->valid)
        return "Game outcome unconfirmed. A matching host event is unavailable.";
    const IzHostLaunchEvent *a = &before->event, *b = &after->event;
    if (!program || !before->hen_process || before->hen_process != after->hen_process ||
        before->protocol != after->protocol || !b->process_id || b->process_id == a->process_id ||
        b->program_id != program || a->observed == UINT32_MAX || b->observed != a->observed + 1)
        return "Game outcome unconfirmed. The host record does not identify this request.";
    if (b->overlay_result)
        return "The host reported a RomFS error for this process. Check files or retry without user mods.";
    if (a->resumed == UINT32_MAX || b->resumed != a->resumed + 1 || b->resume_result)
        return "The host observed this process. Completion of startup is unconfirmed.";
    if (a->published == UINT32_MAX || b->published != a->published + 1)
        return "The host resumed this process. RomFS publication is unconfirmed.";
    return "The host published RomFS and resumed this process. In-game progress requires a save/load check.";
}

bool iz_write_launch_observation(const LfsGame *g, const LfsPreview *preview, uint64_t program,
                                 const IzLaunchObservation *before, const IzLaunchObservation *after,
                                 const char *request_state, const char *mod_request) {
    char path[512], tmp[512], prev[512];
    const int n = snprintf(path,sizeof path,"%s/" IZ_LAST_LAUNCH_LOG,g->data);
    if (n < 0 || (size_t)n + sizeof ".previous" > sizeof path) return false;
    memcpy(tmp,path,n); strcpy(tmp+n,".tmp");
    memcpy(prev,path,n); strcpy(prev+n,".previous");
    struct stat st;
    bool active = lstat(path,&st) == 0;
    if (active ? !S_ISREG(st.st_mode) : errno != ENOENT) return false;
    if (!lstat(tmp,&st) && (!S_ISREG(st.st_mode) || unlink(tmp))) return false;
    FILE *f = fopen(tmp,"wx");
    if (!f) return false;
    const bool own = preview->donor && preview->self && !preview->sdsaves;
    const char *save_path = own ? g->self_saves : g->saves;
    const char *slot = save_path ? strrchr(save_path,'/') : NULL;
    const char *route = !preview->donor ? "undetermined" : preview->sdsaves ? "direct microSD" :
                        own ? (save_path ? "own-game slot exchange" : "installed game") : "donor exchange";
    char kit[512];
    snprintf(kit, sizeof kit, "%s", g->home && *g->home ? g->home : "unavailable");
    for (char *p = kit; *p; ++p)
        if ((unsigned char)*p < 32 || (unsigned char)*p == 127) *p = '?';
    fprintf(f, "Attempt %016llx\nGame %016llx\nDonor %016llx\nExpected program %016llx\n"
            "Account saves: %s\nRequested slot: %s\nPrepared folder: %s\nRequested RomFS mods:\n%.*s\n%s\n%s\n",
            (unsigned long long)g->attempt, (unsigned long long)g->title,
            (unsigned long long)preview->donor,(unsigned long long)program,
            route, slot ? slot+1 : own ? "none" : "unavailable", kit, IZ_MOD_REPORT_CAP-1,
            mod_request, request_state, iz_match_launch_observation(program,before,after));
    if (after && after->valid) {
        const IzHostLaunchEvent *e = &after->event;
        fprintf(f, "Host sample: PID %llu, program %016llx, stage %u, RomFS result 0x%x, files %u, route %u.\n",
                (unsigned long long)e->process_id,(unsigned long long)e->program_id,
                e->stage,e->overlay_result,e->files,e->route);
    }
    bool ok = !ferror(f) && !fflush(f) && !fsync(fileno(f));
    if (fclose(f)) ok = false;
    return iz_finish_config(path,prev,tmp,active,ok);
}
