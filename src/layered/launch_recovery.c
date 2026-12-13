#include "launch_recovery.h"
#include "launch_observation.h"
#include "return_snapshot.h"
#include "save_slot.h"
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
    uint64_t native_epoch;
    char data[DIR_CAP];
    unsigned requested_slot;
    bool legacy_slot;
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
    [IZ_RECOVERY_RESTORED] = {"restored", "BreRun restored the donor files."},
    [IZ_RECOVERY_ROLLED_BACK] = {"rolled-back", "BreRun undid launch preparation."},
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
    id->requested_slot = 0;
    id->legacy_slot = false;
    // These are fixed header fields before mod names, paths and other free text.
    static const char direct[] = "Account saves: direct microSD\nRequested slot: ";
    static const char offered[] = "\nPost-session copy: confirm play and closure\n";
    at += n + 1;
    // Never derive a time from user-controlled folder or mod names.
    id->native_epoch = 0;
    const char *stamp = at;
    static const char *const labels[] = {"Account saves: ", "Requested slot: ", "Post-session copy: "};
    for (unsigned i = 0; i < 3; ++i) {
        if (strncmp(stamp, labels[i], strlen(labels[i]))) { stamp = NULL; break; }
        stamp = strchr(stamp, '\n');
        if (!stamp) break;
        ++stamp;
    }
    uint64_t seconds;
    if (stamp && field(&stamp, "Native request epoch ", &seconds) && !strncmp(stamp, "Prepared folder: ", 17))
        id->native_epoch = seconds;
    if (!strncmp(at, direct, sizeof direct - 1)) {
        const char *name = at + sizeof direct - 1;
        const size_t length = strcspn(name, "\n");
        char leaf[11];
        if (length < sizeof leaf && !strncmp(name + length, offered, sizeof offered - 1)) {
            memcpy(leaf, name, length);
            leaf[length] = 0;
            id->requested_slot = iz_layered_slot_number(leaf);
            id->legacy_slot = !strcmp(leaf, "save-lfs");
        }
    }
    return true;
}

// The original directory may be a custom NRO location. Accept only real SD
// directories, a recognized per-game leaf and an exact slot/report file name.
static bool data_dir(const char *path, uint64_t game, const char *leaf, char out[DIR_CAP]) {
    if (!path) return false;
    const char *last = strrchr(path, '/');
    if (!last || !game || strncmp(path, "sdmc:/", 6) || (size_t)(last - path) >= DIR_CAP) return false;
    if (leaf ? strcmp(last + 1, leaf) != 0 : !iz_layered_slot_number(last + 1)) return false;
    memcpy(out, path, last - path);
    out[last - path] = 0;
    if (!leaf) {
        char *parent = strrchr(out, '/');
        if (!parent || strcmp(parent, "/saves")) return false;
        *parent = 0;
    }
    char *name = strrchr(out, '/');
    if (!name) return false;
    char title[17];
    game &= ~UINT64_C(0xfff);
    snprintf(title, sizeof title, "%016llX", (unsigned long long)game);
    if (!game || name - out < 9 || memcmp(name - 8, "contents/", 9) || strcmp(name + 1, title)) return false;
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

static bool startup_window(const Identity *id, int64_t now, IzStartupFaultReader reader,
                           char *note, size_t room) {
    char fault[128] = {0};
    if (!reader || !id->native_epoch || (id->game >> 56) != 4 || !iz_native_program_pair(id->donor, id->program) ||
        now <= 0 || id->native_epoch > (uint64_t)now ||
        id->native_epoch > INT64_MAX - 120) return false;
    const int64_t start = (int64_t)id->native_epoch;
    const int64_t end = now - start > 120 ? start + 120 : now;
    const int result = reader(fault, sizeof fault, start, end);
    fault[sizeof fault-1] = 0;
    if (result == IZ_REPORT_CODE && *fault)
        snprintf(note, room, "System report during startup (time match only, program unconfirmed): %s", fault);
    else if (result == IZ_REPORT_COVERAGE && *fault)
        snprintf(note, room, "%s Game startup unconfirmed.", fault);
    else
        snprintf(note, room, "%s", result < 0 ? "System reports unavailable. Startup outcome unknown." :
                 "No startup fault found in recent system reports. Game startup unconfirmed.");
    return true;
}

bool iz_native_startup_note(const char *slot, uint64_t game, uint64_t attempt, uint64_t nonce,
                            uint64_t donor, uint64_t program, int64_t now, IzStartupFaultReader reader,
                            char *note, size_t room) {
    char data[DIR_CAP], path[DIR_CAP + 48];
    Identity id;
    if (!note || !room) return false;
    *note = 0;
    if (!reader || !attempt || !nonce || (game >> 56) != 4 || !iz_native_program_pair(donor, program) ||
        !data_dir(slot, game, NULL, data)) return false;
    snprintf(path, sizeof path, "%s/" IZ_LAST_LAUNCH_LOG, data);
    if (!read_header(path, &id) || id.game != game || id.donor != donor || id.program != program ||
        id.attempt != attempt || id.nonce != nonce || strcmp(id.data, data) ||
        !startup_window(&id, now, reader, note, room)) return false;
    // The global recovery log is replaced on the next launch. Retain the
    // time-qualified observation beside this game's attempt for comparison.
    // Recovery is already complete: a diagnostic write must never block it.
    struct stat st;
    snprintf(path, sizeof path, "%s/layered-log.txt", data);
    if (!lstat(path, &st) && S_ISREG(st.st_mode) && st.st_size >= 0 && st.st_size < 4 * 1024 * 1024) {
        FILE *history = fopen(path, "a");
        if (history) {
            fprintf(history, "\nReturn " HEX " | donor " HEX " | %s\n", attempt, donor, note);
            fclose(history);
        }
    }
    return true;
}

/* Report replacement can leave its previous name or a temporary file. That
 * is an unfinished update, so it cannot make a different report eligible. */
static int report_presence(const char *path, uint64_t game) {
    struct stat status;
    if (!lstat(path, &status)) {
        char data[DIR_CAP];
        return S_ISREG(status.st_mode) && data_dir(path, game, IZ_LAST_LAUNCH_LOG, data) ? 1 : -1;
    }
    if (errno != ENOENT) return -1;
    char pending[DIR_CAP + 48];
    static const char *const suffixes[] = {".previous", ".tmp"};
    for (size_t i = 0; i < sizeof suffixes / sizeof *suffixes; ++i) {
        const int length = snprintf(pending, sizeof pending, "%s%s", path, suffixes[i]);
        if (length < 0 || (size_t)length >= sizeof pending || !lstat(pending, &status) || errno != ENOENT) return -1;
    }
    return 0;
}

bool iz_locate_last_launch_report(const IzTitleDataCandidates *folders, uint64_t game,
                                  char *path, size_t capacity, const char **error) {
    const int preferred = report_presence(path, game);
    if (preferred == 1) return true;
    *error = "Could not open the log on the SD card.";
    if (preferred < 0) return false;

    char chosen[DIR_CAP + 48] = {0};
    for (size_t i = 0; i < folders->count; ++i) {
        char candidate[DIR_CAP + 48];
        const int length = snprintf(candidate, sizeof candidate, "%s/" IZ_LAST_LAUNCH_LOG, folders->paths[i]);
        if (length < 0 || length >= (int)sizeof candidate || (size_t)length >= capacity) return false;
        if (!strcmp(candidate, path)) continue;
        const int present = report_presence(candidate, game);
        if (present < 0) return false;
        if (!present) continue;
        if (*chosen) {
            *error = "More than one LayeredFS launch report was found in the other data folders.";
            return false;
        }
        strcpy(chosen, candidate);
    }
    if (!*chosen) {
        *error = "This log has not been created yet.";
        return false;
    }
    char data[DIR_CAP];
    Identity id;
    if (!data_dir(chosen, game, IZ_LAST_LAUNCH_LOG, data) || !read_header(chosen, &id) ||
        id.game != game || strcmp(data, id.data)) {
        *error = "Could not match this launch report to its game and folder.";
        return false;
    }
    strcpy(path, chosen);
    return true;
}

// The receipt repeats the actual donor/program even if power was lost before
// the initial (unresolved) report was replaced by the resolved launch report.
static IzRecoveryPhase receipt(const Identity *id, char *detail, size_t room, unsigned *verified_slot) {
    if (verified_slot) *verified_slot = 0;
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
    // Numbered slots keep their existing receipt format. An earlier slot's
    // receipt identifies its exact directory even after Slot 1 is reassigned.
    const bool legacy_slot = !strncmp(bytes, "BreRun recovery 3\n", sizeof "BreRun recovery 3\n" - 1);
    const bool numbered_slot = !strncmp(bytes, "BreRun recovery 2\n", sizeof "BreRun recovery 2\n" - 1);
    snprintf(expected, sizeof expected, "BreRun recovery %d\n" HEX " " HEX " " HEX "\n",
             legacy_slot ? 3 : numbered_slot ? 2 : 1,
             id->attempt, id->game, id->nonce);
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
    unsigned direct_slot = 0;
    if (legacy_slot || numbered_slot) {
        static const char prefix[] = "Direct slot ";
        if (strncmp(end, prefix, sizeof prefix - 1)) return IZ_RECOVERY_UNCONFIRMED;
        end += sizeof prefix - 1;
        if (legacy_slot) {
            static const char name[] = "save-lfs\n";
            if (strncmp(end, name, sizeof name - 1)) return IZ_RECOVERY_UNCONFIRMED;
            end += sizeof name - 1;
            direct_slot = 1;
        } else {
            if (*end < '0' || *end > '9' || end[1] != '\n') return IZ_RECOVERY_UNCONFIRMED;
            direct_slot = (unsigned)(*end - '0');
            end += 2;
        }
    }
    n = strcspn(end, "\r\n");
    if (n >= DETAIL_CAP || strcmp(end + n, "\n")) return IZ_RECOVERY_UNCONFIRMED;
    for (size_t i = 0; i < n; ++i)
        if ((unsigned char)end[i] < 32 || (unsigned char)end[i] == 127) return IZ_RECOVERY_UNCONFIRMED;
    for (unsigned i = IZ_RECOVERY_STAGED; i < sizeof phases / sizeof *phases; ++i) {
        if (strcmp(at, phases[i].key)) continue;
        if (verified_slot && id->legacy_slot == legacy_slot) *verified_slot = direct_slot;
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
    return receipt(&id, detail, room, NULL);
}

bool iz_launch_rollback_recorded(const char *slot, uint64_t game, uint64_t attempt, uint64_t nonce,
                                 uint64_t donor, uint64_t program) {
    Identity id = {.game=game,.attempt=attempt,.nonce=nonce,.donor=donor,.program=program};
    if (!attempt || !nonce || !donor || !program || !data_dir(slot, game, NULL, id.data)) return false;
    const IzRecoveryPhase phase = receipt(&id, NULL, 0, NULL);
    return phase == IZ_RECOVERY_ROLLING_BACK || phase == IZ_RECOVERY_ROLLBACK_INCOMPLETE ||
        phase == IZ_RECOVERY_ROLLED_BACK || phase == IZ_RECOVERY_ROLLBACK_WARNING;
}

void iz_record_recovery(const char *slot, uint64_t game, uint64_t attempt, uint64_t nonce, uint64_t donor,
                        uint64_t program, bool direct, IzRecoveryPhase phase, const char *detail) {
    char data[DIR_CAP], path[DIR_CAP + 48], prev[DIR_CAP + 48], tmp[DIR_CAP + 48];
    if (!slot || !attempt || !nonce || !donor || !program || phase < IZ_RECOVERY_STAGED ||
        (unsigned)phase >= sizeof phases / sizeof *phases || !data_dir(slot, game, NULL, data))
        return;
    snprintf(path, sizeof path, "%s/" IZ_LAST_LAUNCH_LOG, data);
    Identity id;
    if (!read_header(path, &id) || id.game != game || id.attempt != attempt || id.nonce != nonce ||
        strcmp(id.data, data) || (id.donor && id.donor != donor) || (id.program && id.program != program))
        return;
    const char *slot_name = strrchr(slot, '/') + 1;
    const unsigned slot_number = iz_layered_slot_number(slot_name);
    const bool legacy_slot = direct && !strcmp(slot_name, "save-lfs");
    id.donor = donor;
    id.program = program;
    IzRecoveryPhase old = receipt(&id, NULL, 0, NULL);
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
    fprintf(
        f, "BreRun recovery %d\n" HEX " " HEX " " HEX "\nDonor " HEX "\nProgram " HEX "\n%s\n%s\nDirect slot ",
        legacy_slot ? 3 : 2, attempt, game, nonce, donor, program, data, phases[phase].key);
    if (legacy_slot) fprintf(f, "save-lfs\n%s\n", text);
    else fprintf(f, "%u\n%s\n", direct ? slot_number : 0, text);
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

// Recheck a completed native request only when its report is explicitly
// opened. This also covers a report written by an earlier BreRun version.
// Never change the stored launch/recovery evidence or infer a game result.
bool iz_review_native_startup(const char *path, uint64_t game, IzDiagnosticLog *view,
                              int64_t now, IzStartupFaultReader reader) {
    Identity id, disk;
    char data[DIR_CAP], note[256];
    if (!path || !view || !view->text || view->cropped || view->tail_unavailable ||
        (game >> 56) != 4 || !identity(view->text, &id) || id.game != game || !id.native_epoch ||
        !data_dir(path, game, IZ_LAST_LAUNCH_LOG, data) || strcmp(data, id.data) ||
        !read_header(path, &disk) || disk.attempt != id.attempt || disk.nonce != id.nonce ||
        disk.game != game || disk.program != id.program || disk.donor != id.donor ||
        disk.native_epoch != id.native_epoch || strcmp(disk.data, data) ||
        receipt(&id, NULL, 0, NULL) != IZ_RECOVERY_RESTORED) return false;
    // A later failure in the launcher should not be attributed to the game.
    // Restrict the window further if the receipt has a usable timestamp.
    char record[DIR_CAP+48];
    struct stat st;
    snprintf(record, sizeof record, "%s/" RECEIPT, data);
    if (lstat(record, &st) || !S_ISREG(st.st_mode)) return false;
    if (st.st_mtime > 0 && (uint64_t)st.st_mtime >= id.native_epoch && st.st_mtime < now)
        now = st.st_mtime;
    if (!startup_window(&id, now, reader, note, sizeof note)) return false;
    return iz_append_diagnostic_note(view, note);
}

// A candidate lives only between the foreground recovery worker and its joined
// UI thread. The durable source for a later retry is the per-game receipt.
static IzReturnSnapshot foreground_snapshot;

bool iz_return_snapshot_offer(const char *path, uint64_t game, IzReturnSnapshot *out) {
    char data[DIR_CAP];
    Identity id;
    if (!out) return false;
    *out = (IzReturnSnapshot){0};
    if (!data_dir(path, game, IZ_LAST_LAUNCH_LOG, data) || !read_header(path, &id) || id.game != game || !id.donor ||
        !id.program || strcmp(data, id.data) || !id.requested_slot)
        return false;
    unsigned slot = 0;
    if (receipt(&id, NULL, 0, &slot) != IZ_RECOVERY_RESTORED || slot != id.requested_slot) return false;
    *out = (IzReturnSnapshot){.game = game, .attempt = id.attempt, .nonce = id.nonce, .slot = slot,
                              .legacy_slot = id.legacy_slot};
    // data_dir has already bounded the directory and checked the exact file name.
    strcpy(out->report, path);
    return true;
}

bool iz_return_snapshot_from_slot(const char *slot, uint64_t game, uint64_t attempt, uint64_t nonce,
                                  IzReturnSnapshot *out) {
    char data[DIR_CAP], path[DIR_CAP + 48];
    if (!data_dir(slot, game, NULL, data)) return false;
    snprintf(path, sizeof path, "%s/" IZ_LAST_LAUNCH_LOG, data);
    IzReturnSnapshot candidate;
    const char *slot_name = strrchr(slot, '/') + 1;
    if (!iz_return_snapshot_offer(path, game, &candidate) || candidate.attempt != attempt ||
        candidate.nonce != nonce || candidate.slot != iz_layered_slot_number(slot_name) ||
        candidate.legacy_slot != !strcmp(slot_name, "save-lfs") ||
        iz_return_snapshot_published(slot, attempt, nonce))
        return false;
    *out = candidate;
    return true;
}

void iz_queue_return_snapshot(const IzReturnSnapshot *offer) {
    foreground_snapshot = offer ? *offer : (IzReturnSnapshot){0};
}

bool iz_take_return_snapshot_offer(IzReturnSnapshot *out) {
    if (!out) return false;
    *out = foreground_snapshot;
    foreground_snapshot = (IzReturnSnapshot){0};
    return out->nonce != 0;
}

IzSaveBackupResult iz_commit_return_snapshot(const IzReturnSnapshot *request, char *message, size_t room) {
    IzReturnSnapshot checked;
    const char *why = "The completed session no longer matches this report. Reopen Last LayeredFS launch.";
    IzSaveBackupResult result = IZ_SAVE_BACKUP_ERROR;
    if (request && iz_return_snapshot_offer(request->report, request->game, &checked) &&
        checked.attempt == request->attempt && checked.nonce == request->nonce && checked.slot == request->slot &&
        checked.legacy_slot == request->legacy_slot) {
        char data[DIR_CAP], slot[DIR_CAP + 16], published[512];
        if (data_dir(checked.report, checked.game, IZ_LAST_LAUNCH_LOG, data)) {
            if (!iz_game_slot_path(data, checked.slot, slot, sizeof slot)) return IZ_SAVE_BACKUP_ERROR;
            result = iz_snapshot_returned_slot(slot, checked.attempt, checked.nonce, published, sizeof published);
            if (result == IZ_SAVE_BACKUP_DONE)
                why = "The verified copy is in this slot's save history.";
            else if (result == IZ_SAVE_BACKUP_EMPTY)
                why = "This slot has no profile save files to copy.";
            else if (errno == ENOSPC)
                why = "Not enough free space on the microSD. Free some space and retry.";
            else
                why = "Could not verify or publish the copy. Check the microSD and retry.";
        }
    }
    if (message && room) snprintf(message, room, "%s", why);
    return result;
}
