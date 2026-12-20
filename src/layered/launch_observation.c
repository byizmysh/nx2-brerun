#include "launch_observation.h"
#include "modsets.h"
#include "../settings.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define HOST_BASELINE "Host baseline v2 "

static bool matching_process(uint64_t program, const IzLaunchObservation *before,
                             const IzLaunchObservation *after) {
    const IzHostLaunchEvent *a = &before->event, *b = &after->event;
    return program && before->hen_process && before->hen_process == after->hen_process &&
           before->protocol == after->protocol && !after->event.hook_result && b->process_id &&
           b->process_id != a->process_id && b->program_id == program &&
           a->observed != UINT32_MAX && b->observed == a->observed + 1;
}

const char *iz_match_launch_observation(uint64_t program, const IzLaunchObservation *before,
                                        const IzLaunchObservation *after) {
    if (!before || !after || !before->valid || !after->valid)
        return "Game outcome unconfirmed. A matching host event is unavailable.";
    const IzHostLaunchEvent *a = &before->event, *b = &after->event;
    if (!matching_process(program,before,after))
        return "Game outcome unconfirmed. The host record does not identify this request.";
    if (b->overlay_result)
        return "The host reported a RomFS error for this process. Check files or retry without user mods.";
    if (a->resumed == UINT32_MAX || b->resumed != a->resumed + 1 || b->resume_result)
        return "The host observed this process. Completion of startup is unconfirmed.";
    if (a->published == UINT32_MAX || b->published != a->published + 1)
        return "The host resumed this process. RomFS publication is unconfirmed.";
    return "The host published RomFS and resumed this process. In-game progress requires a save/load check.";
}

static bool hex_field(const char **at, unsigned digits, uint64_t *value) {
    uint64_t result = 0;
    for (unsigned i = 0; i < digits; ++i) {
        char ch = *(*at)++;
        if (ch >= '0' && ch <= '9') result = result * 16 + (unsigned)(ch-'0');
        else if (ch >= 'a' && ch <= 'f') result = result * 16 + (unsigned)(ch-'a') + 10;
        else return false;
    }
    *value = result;
    return true;
}

bool iz_observe_return(const char *report, uint64_t game, uint64_t viewer_pid,
                       const IzLaunchObservation *now, char *note, size_t room) {
    if (!report || !game || !note || !room) return false;
    const char *line = strstr(report, "\n" HOST_BASELINE);
    if (!line) return false; // v1 did not pin the process of a pending observation.
    const char *at = line + sizeof("\n" HOST_BASELINE) - 1;
    uint64_t attempt, report_game, program, hen_process, previous_process, process;
    uint64_t protocol, observed, resumed, published;
    uint64_t *const fields[] = {&attempt, &report_game, &program, &hen_process, &previous_process, &process,
                                &protocol, &observed, &resumed, &published};
    for (unsigned i = 0; i < sizeof fields / sizeof *fields; ++i) {
        if (i && *at++ != ' ') return false;
        if (!hex_field(&at, i < 6 ? 16 : 8, fields[i])) return false;
    }
    if (strcmp(at,"\n") || !attempt || game != report_game || !program || !hen_process || !process ||
        process == previous_process) return false;
    char start[64];
    snprintf(start,sizeof start,"Attempt %016" PRIx64 "\nGame %016" PRIx64 "\n",attempt,game);
    if (strncmp(report,start,strlen(start))) return false;
    const char *donor_line = report + strlen(start);
    uint64_t donor;
    if (strncmp(donor_line,"Donor ",6)) return false;
    donor_line += 6;
    if (!hex_field(&donor_line,16,&donor) || !donor) return false;
    char expected[48];
    snprintf(expected,sizeof expected,"\nExpected program %016" PRIx64 "\n",program);
    if (strncmp(donor_line,expected,strlen(expected))) return false;
    IzLaunchObservation before = {.valid=true,.hen_process=hen_process,.protocol=(uint32_t)protocol,
        .event={.process_id=previous_process,.observed=(uint32_t)observed,.resumed=(uint32_t)resumed,.published=(uint32_t)published}};
    int n;
    if (!viewer_pid || viewer_pid == process || !now || !now->valid || now->event.process_id != process ||
        !matching_process(program, &before, now)) {
        n = snprintf(note, room, "On return: no single matching game process could be confirmed.\n");
    } else {
        n = snprintf(note, room, "On return: PID %" PRIu64 ", stage %u, RomFS result 0x%x.\n%s\n",
                     now->event.process_id, now->event.stage, now->event.overlay_result,
                     iz_match_launch_observation(program, &before, now));
    }
    return n >= 0 && (size_t)n < room;
}

bool iz_write_launch_observation(const LfsGame *g, const LfsPreview *preview, uint64_t program,
                                 const IzLaunchObservation *before, const IzLaunchObservation *after,
                                 const char *request_state, const char *mod_request, bool allow_host_evidence) {
    // A neighbouring launch can produce a matching Program ID and new PID even
    // when Horizon explicitly declined this request.
    if (!allow_host_evidence) after = NULL;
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
    // A handoff can end this process before it writes a second report.
    // The timestamp scopes a read-only error query, never proof of launch.
    char started[48] = "";
    const bool native = g->kind == 2 && (g->title >> 56) == 4 && iz_native_program_pair(preview->donor, program);
    const bool ready = !before && !after && !strcmp(request_state, IZ_LAUNCH_READY);
    if (native && allow_host_evidence && (ready || (before && after))) {
        const time_t stamp = time(NULL);
        if (stamp > 0) snprintf(started,sizeof started,"Native request epoch %016" PRIx64 "\n",(uint64_t)stamp);
    }
    fprintf(f, "Attempt %016llx\nGame %016llx\nDonor %016llx\nExpected program %016llx\n"
            "Recovery ID %016llx\nReport folder %s\nAccount saves: %s\nRequested slot: %s\nPost-session copy: %s\n%sPrepared folder: %s\n",
            (unsigned long long)g->attempt, (unsigned long long)g->title,
            (unsigned long long)preview->donor,(unsigned long long)program,
            (unsigned long long)g->recovery_nonce,g->data,route, slot ? slot+1 : own ? "none" : "unavailable",
            allow_host_evidence && preview->donor && program && preview->sdsaves ? "confirm play and closure" : "unavailable",
            started, kit);
    if (preview->donor) {
        fprintf(f, "Startup logo: game %s, donor %s.\n", br_logo_name(preview->game_logo),
                br_logo_name(preview->startup_user.logo));
        if (br_logo_risk(preview->game_logo, preview->startup_user.logo)) fprintf(f, "%s\n", BR_LOGO_TIP);
    }
    if (preview->donor && (g->kind == 2 || g->kind == 3))
        fprintf(f, "Donor startup user: %s. %s\n", lfs_startup_user_label(preview->startup_user),
                !g->require_user ? "Profile selection by Horizon is unconfirmed." :
                preview->user_selected ? "User selected for this request. In-game use is unconfirmed." :
                "No user selected for this request.");
    if (native && preview->sdsaves && !preview->self && slot)
        fprintf(f, "Shared device save requested: %s/device. In-game access is unconfirmed.\n", slot + 1);
    // Keep the terminal request/outcome/sample group contiguous. The viewer
    // uses this boundary to discard stale evidence after a refused launch.
    fprintf(f, "Requested RomFS mods:\n%.*s\n%s\n%s\n", IZ_MOD_REPORT_CAP-1,
            mod_request, request_state, iz_match_launch_observation(program,before,after));
    if (after && after->valid) {
        const IzHostLaunchEvent *e = &after->event;
        fprintf(f, "%s: PID %llu, program %016llx, stage %u, RomFS result 0x%x, files %u, route %u.\n",
                native && before && before->valid && e->process_id == before->event.process_id ?
                    "Previous host, launch unconfirmed" : "Host sample",
                (unsigned long long)e->process_id,(unsigned long long)e->program_id,
                e->stage,e->overlay_result,e->files,e->route);
    }
    // A window with no identifiable new game process cannot be resolved by a
    // future event. Only an observed process still awaiting resume gets a follow-up.
    if (before && before->valid && after && after->valid && g->attempt && matching_process(program,before,after) &&
        after->event.resumed == before->event.resumed && !after->event.overlay_result) {
        fprintf(f, HOST_BASELINE "%016" PRIx64 " %016" PRIx64 " %016" PRIx64 " %016" PRIx64
                " %016" PRIx64 " %016" PRIx64 " %08x %08x %08x %08x\n", g->attempt, g->title, program,
                before->hen_process, before->event.process_id, after->event.process_id, before->protocol,
                before->event.observed, before->event.resumed, before->event.published);
    }
    bool ok = !ferror(f) && !fflush(f) && !fsync(fileno(f));
    if (fclose(f)) ok = false;
    return iz_finish_config(path,prev,tmp,active,ok);
}
