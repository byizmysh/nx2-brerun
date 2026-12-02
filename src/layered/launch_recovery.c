#include "launch_recovery.h"
#include "launch_observation.h"
#include "../settings.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define RECEIPT "last-layered-recovery.txt"
#define HEX "%016" PRIx64
enum { DIR_CAP = 256, DETAIL_CAP = 320 };

typedef struct {
    uint64_t attempt, game, donor, program, nonce;
    char data[DIR_CAP];
} Identity;

static const struct {
    const char *key, *note;
} phases[] = {
    [IZ_RECOVERY_LEGACY] = {NULL, "This report has no verifiable recovery ID. Donor recovery is unconfirmed."},
    [IZ_RECOVERY_UNCONFIRMED] = {NULL, "No verified donor recovery result was recorded for this launch."},
    [IZ_RECOVERY_STAGED] = {"staged", "BreRun recorded a donor recovery journal. Completion is unconfirmed."},
    [IZ_RECOVERY_RESTORING] = {"restoring", "BreRun started restoring the donor. Completion is unconfirmed."},
    [IZ_RECOVERY_ROLLING_BACK] = {"rolling-back",
                                  "BreRun started undoing launch preparation. Completion is unconfirmed."},
    [IZ_RECOVERY_INCOMPLETE] = {"incomplete", "Donor recovery stopped. Reopen BreRun to retry."},
    [IZ_RECOVERY_ROLLBACK_INCOMPLETE] = {"rollback-incomplete",
                                         "Undoing launch preparation stopped. Reopen BreRun to retry."},
    [IZ_RECOVERY_RESTORED] = {"restored", "BreRun restored the donor files and cleared this launch's journal."},
    [IZ_RECOVERY_ROLLED_BACK] = {"rolled-back", "BreRun undid launch preparation and cleared its journal."},
    [IZ_RECOVERY_WARNING] = {"warning", "BreRun restored the donor files with a save warning."},
    [IZ_RECOVERY_ROLLBACK_WARNING] = {"rollback-warning", "BreRun undid launch preparation with a save warning."}};

const char *iz_recovery_description(IzRecoveryPhase p) {
    return (unsigned)p < sizeof phases / sizeof *phases ? phases[p].note : NULL;
}

static bool field(const char **at, const char *prefix, uint64_t *value) {
    size_t n = strlen(prefix);
    if (strncmp(*at, prefix, n)) return false;
    const char *s = *at + n;
    if (strspn(s, "0123456789abcdef") != 16 || s[16] != '\n') return false;
    *value = strtoull(s, NULL, 16);
    *at = s + 17;
    return true;
}

static bool identity(const char *at, Identity *id) {
    if (!at || !field(&at, "Attempt ", &id->attempt) || !field(&at, "Game ", &id->game) ||
        !field(&at, "Donor ", &id->donor) || !field(&at, "Expected program ", &id->program) ||
        !field(&at, "Recovery ID ", &id->nonce) || strncmp(at, "Report folder ", 14))
        return false;
    at += 14;
    const size_t n = strcspn(at, "\r\n");
    if (!id->attempt || !id->game || !id->nonce || !n || n >= sizeof id->data || at[n] != '\n') return false;
    memcpy(id->data, at, n);
    id->data[n] = 0;
    return true;
}

// The original directory may be a custom NRO location. Accept only real SD
// directories, a recognized per-game leaf and an exact slot/report file name.
static bool data_dir(const char *path, uint64_t game, const char *leaf, char out[DIR_CAP]) {
    if (!path) return false;
    const char *last = strrchr(path, '/');
    if (!last || !game || strncmp(path, "sdmc:/", 6) || (size_t)(last - path) >= DIR_CAP) return false;
    if (leaf ? strcmp(last + 1, leaf) != 0
             : (strncmp(last + 1, "save-lfs-", 9) || last[10] < '1' || last[10] > '9' || last[11]))
        return false;
    memcpy(out, path, last - path);
    out[last - path] = 0;
    char *name = strrchr(out, '/');
    if (!name) return false;
    char nup[32], nsz[32], layered[40];
    game &= ~UINT64_C(0xfff);
    snprintf(nup, sizeof nup, "nup-" HEX, game);
    snprintf(nsz, sizeof nsz, "nsz-" HEX, game);
    snprintf(layered, sizeof layered, "%s-layeredfs", nsz);
    if (!game || (strcmp(name + 1, nup) && strcmp(name + 1, nsz) && strcmp(name + 1, layered))) return false;
    for (char *p = out + 6; *p;) {
        char *end = strchr(p, '/');
        if (end) *end = 0;
        struct stat st;
        bool ok =
            *p && strcmp(p, ".") && strcmp(p, "..") && !strpbrk(p, "\\:") && !lstat(out, &st) && S_ISDIR(st.st_mode);
        for (const unsigned char *ch = (const unsigned char *)p; ok && *ch; ++ch)
            if (*ch < 32 || *ch == 127) ok = false;
        if (end) *end = '/';
        if (!ok) return false;
        if (!end) break;
        p = end + 1;
    }
    return true;
}

static bool regular(const char *path) {
    struct stat st;
    return !lstat(path, &st) && S_ISREG(st.st_mode);
}

static bool read_header(const char *path, Identity *id) {
    FILE *f = regular(path) ? fopen(path, "rb") : NULL;
    if (!f) return false;
    char data[640];
    size_t n = fread(data, 1, sizeof data - 1, f);
    bool ok = !ferror(f);
    if (fclose(f)) ok = false;
    data[n] = 0;
    return ok && identity(data, id);
}

// The receipt repeats the actual donor/program even if power was lost before
// the initial (unresolved) report was replaced by the resolved launch report.
static IzRecoveryPhase receipt(const Identity *id, char *detail, size_t room) {
    char path[DIR_CAP + 48], bytes[832], expected[144];
    snprintf(path, sizeof path, "%s/" RECEIPT, id->data);
    struct stat st;
    if (lstat(path, &st)) {
        if (errno != ENOENT) return IZ_RECOVERY_UNCONFIRMED;
        snprintf(path, sizeof path, "%s/" RECEIPT ".previous", id->data);
        if (lstat(path, &st)) return IZ_RECOVERY_UNCONFIRMED;
    }
    if (!S_ISREG(st.st_mode)) return IZ_RECOVERY_UNCONFIRMED;
    FILE *f = fopen(path, "rb");
    if (!f) return IZ_RECOVERY_UNCONFIRMED;
    size_t n = fread(bytes, 1, sizeof bytes - 1, f);
    bool ok = feof(f) && !ferror(f) && !memchr(bytes, 0, n);
    if (fclose(f)) ok = false;
    if (!ok) return IZ_RECOVERY_UNCONFIRMED;
    bytes[n] = 0;
    snprintf(expected, sizeof expected, "BreRun recovery 1\n" HEX " " HEX " " HEX "\n", id->attempt, id->game,
             id->nonce);
    if (strncmp(bytes, expected, strlen(expected))) return IZ_RECOVERY_UNCONFIRMED;
    const char *at = bytes + strlen(expected);
    uint64_t donor, program;
    if (!field(&at, "Donor ", &donor) || !field(&at, "Program ", &program) || !donor || !program ||
        (id->donor && id->donor != donor) || (id->program && id->program != program))
        return IZ_RECOVERY_UNCONFIRMED;
    size_t dir = strlen(id->data);
    if (strncmp(at, id->data, dir) || at[dir] != '\n') return IZ_RECOVERY_UNCONFIRMED;
    at += dir + 1;
    char *end = strchr(at, '\n');
    if (!end) return IZ_RECOVERY_UNCONFIRMED;
    *end++ = 0;
    n = strcspn(end, "\r\n");
    if (n >= DETAIL_CAP || strcmp(end + n, "\n")) return IZ_RECOVERY_UNCONFIRMED;
    for (size_t i = 0; i < n; ++i)
        if ((unsigned char)end[i] < 32 || (unsigned char)end[i] == 127) return IZ_RECOVERY_UNCONFIRMED;
    for (unsigned i = IZ_RECOVERY_STAGED; i < sizeof phases / sizeof *phases; ++i) {
        if (strcmp(at, phases[i].key)) continue;
        if (detail && room) snprintf(detail, room, "%.*s", (int)n, end);
        return (IzRecoveryPhase)i;
    }
    return IZ_RECOVERY_UNCONFIRMED;
}

IzRecoveryPhase iz_read_recovery(const char *path, const char *report, uint64_t game, char *detail, size_t room) {
    Identity id;
    if (room && detail) detail[0] = 0;
    if (!identity(report, &id)) return IZ_RECOVERY_LEGACY;
    char data[DIR_CAP];
    if (id.game != game || !data_dir(path, game, IZ_LAST_LAUNCH_LOG, data) || strcmp(data, id.data))
        return IZ_RECOVERY_UNCONFIRMED;
    return receipt(&id, detail, room);
}

void iz_record_recovery(const char *slot, uint64_t game, uint64_t attempt, uint64_t nonce, uint64_t donor,
                        uint64_t program, IzRecoveryPhase phase, const char *detail) {
    char data[DIR_CAP], path[DIR_CAP + 48], prev[DIR_CAP + 48], tmp[DIR_CAP + 48];
    if (!slot || !attempt || !nonce || !donor || !program || phase < IZ_RECOVERY_STAGED ||
        (unsigned)phase >= sizeof phases / sizeof *phases || !data_dir(slot, game, NULL, data))
        return;
    snprintf(path, sizeof path, "%s/" IZ_LAST_LAUNCH_LOG, data);
    Identity id;
    if (!read_header(path, &id) || id.game != game || id.attempt != attempt || id.nonce != nonce ||
        strcmp(id.data, data) || (id.donor && id.donor != donor) || (id.program && id.program != program))
        return;
    id.donor = donor;
    id.program = program;
    IzRecoveryPhase old = receipt(&id, NULL, 0);
    // A retry after restarting the app still belongs to the failed preparation.
    if (old == IZ_RECOVERY_ROLLING_BACK || old == IZ_RECOVERY_ROLLBACK_INCOMPLETE) {
        if (phase == IZ_RECOVERY_RESTORING) phase = IZ_RECOVERY_ROLLING_BACK;
        if (phase == IZ_RECOVERY_INCOMPLETE) phase = IZ_RECOVERY_ROLLBACK_INCOMPLETE;
        if (phase == IZ_RECOVERY_RESTORED) phase = IZ_RECOVERY_ROLLED_BACK;
        if (phase == IZ_RECOVERY_WARNING) phase = IZ_RECOVERY_ROLLBACK_WARNING;
    }
    // A replay of an already cleared journal cannot replace its verified result.
    if (old == IZ_RECOVERY_RESTORED || old == IZ_RECOVERY_ROLLED_BACK || old == IZ_RECOVERY_WARNING ||
        old == IZ_RECOVERY_ROLLBACK_WARNING)
        return;
    snprintf(path, sizeof path, "%s/" RECEIPT, data);
    snprintf(prev, sizeof prev, "%s/" RECEIPT ".previous", data);
    snprintf(tmp, sizeof tmp, "%s/" RECEIPT ".tmp", data);
    struct stat st;
    bool active = !lstat(path, &st);
    if (active ? !S_ISREG(st.st_mode) : errno != ENOENT) return;
    if (!lstat(prev, &st) && !S_ISREG(st.st_mode)) return;
    if (!lstat(tmp, &st) && (!S_ISREG(st.st_mode) || unlink(tmp))) return;
    FILE *f = fopen(tmp, "wx");
    if (!f) return;
    char text[DETAIL_CAP];
    snprintf(text, sizeof text, "%s", detail ? detail : "");
    for (unsigned char *p = (unsigned char *)text; *p; ++p)
        if (*p < 32 || *p == 127) *p = ' ';
    fprintf(f, "BreRun recovery 1\n" HEX " " HEX " " HEX "\nDonor " HEX "\nProgram " HEX "\n%s\n%s\n%s\n", attempt,
            game, nonce, donor, program, data, phases[phase].key, text);
    bool ok = !ferror(f) && !fflush(f) && !fsync(fileno(f));
    if (fclose(f)) ok = false;
    iz_finish_config(path, prev, tmp, active, ok);
}

void iz_append_launch_recovery(const char *path, uint64_t game, IzDiagnosticLog *view) {
    char detail[DETAIL_CAP], note[512];
    const IzRecoveryPhase phase = iz_read_recovery(path, view->text, game, detail, sizeof detail);
    const char *description = iz_recovery_description(phase);
    if (!description) return;
    snprintf(note, sizeof note, "Donor recovery: %s%s%s\n", description, *detail ? "\n" : "", detail);
    iz_append_diagnostic_note(view, note);
}
