#include "diagnostic_log.h"
#include "direct_crash_paths.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

enum { DIAGNOSTIC_LOG_LIMIT = 64 * 1024 };

bool iz_diagnostic_previous_log_path(char *path, size_t capacity) {
    static const char leaf[] = "/log.prev.txt";
    const size_t length = strnlen(path, capacity);
    if (length == capacity || capacity - length < sizeof leaf) return false;
    memcpy(path + length, leaf, sizeof leaf);
    struct stat status;
    return !lstat(path, &status) && S_ISREG(status.st_mode) && status.st_size > 0;
}

bool iz_diagnostic_crash_path(char *path, size_t capacity, bool previous) {
    const size_t length = strnlen(path, capacity);
    // Reserve room for the longest name even when opening a stable report.
    if (length == capacity || capacity - length < sizeof("/" IZ_CRASH_RETIRED)) return false;
    struct stat status;
    memcpy(path + length, "/" IZ_CRASH_CURRENT, sizeof("/" IZ_CRASH_CURRENT));
    const bool current = !lstat(path, &status) && S_ISREG(status.st_mode) && status.st_size > 0;
    if (current && !previous) return true;

    memcpy(path + length, "/" IZ_CRASH_PREVIOUS, sizeof("/" IZ_CRASH_PREVIOUS));
    const bool prior = !lstat(path, &status) && S_ISREG(status.st_mode) && status.st_size > 0;
    if (prior && (!previous || current)) return true;
    if (previous && !current && !prior) return false;

    // A restart between the two renames may leave only the retired name
    // for the previous report. Never open an unfinished or pending report.
    memcpy(path + length, "/" IZ_CRASH_RETIRED, sizeof("/" IZ_CRASH_RETIRED));
    return !lstat(path, &status) && S_ISREG(status.st_mode) && status.st_size > 0;
}

static bool log_line_starts(const char *line, size_t length, const char *prefix) {
    const size_t size = strlen(prefix);
    return length >= size && !memcmp(line, prefix, size);
}

static bool profile_ipc_reply(const char *line, size_t length, const char *service, const char *reply) {
    const size_t service_size = strlen(service);
    if (!log_line_starts(line, length, service)) return false;
    const char *handle = line + service_size;
    const size_t digits = strspn(handle, "0123456789abcdefABCDEF");
    if (!digits || digits > 16 || digits > length - service_size) return false;
    const char *fields = handle + digits;
    const size_t room = length - service_size - digits;
    static const char type4[] = ") type 4 ", type6[] = ") type 6 ";
    return (log_line_starts(fields, room, type4) || log_line_starts(fields, room, type6)) &&
           log_line_starts(fields + sizeof type4 - 1, room - (sizeof type4 - 1), reply);
}

// Prefer the most recent complete writer sample, including in a clipped log.
// Older Direct logs only record first calls. A presentation counter alone
// cannot tell us whether the player saw an image or heard anything.
const char *iz_direct_media_note(const IzDiagnosticLog *log) {
    if (!log || !log->text || log->tail_unavailable) return NULL;
    static const char prefix[] = "[media] state=";
    static const char ended[] = "[video] VP9 first output failed rc=fa66f action=end-of-stream";
    static const char failed[] = "[movie] VP9 failed at ";
    static const char copied[] = "[movie] VP9 first frame copied to player";
    static const char setup[] = "[movie] VP9 transfer failed at setup rc=200f3, restoring SDK";
    bool transfer_failed = false, sdk_failed = false, setup_refused = false;
    bool sw_retry=false, ram_retry=false;
    bool ended_movie = false, failed_vp9 = false, copied_vp9 = false;
    const char *last = NULL;
    for (const char *line = log->text; line && *line;) {
        const char *end = strchr(line, '\n');
        if (!end) break;
        if (log_line_starts(line, (size_t)(end-line), prefix))
            last = line + sizeof prefix - 1;
        if ((size_t)(end-line) == sizeof ended-1 && !memcmp(line, ended, sizeof ended-1))
            ended_movie = true;
        if (log_line_starts(line, (size_t)(end-line), failed)) failed_vp9 = true;
        if (log_line_starts(line, (size_t)(end-line), copied) ||
            log_line_starts(line, (size_t)(end-line), "[movie] VP9 transfer texture delivered")) copied_vp9 = true;
        // Match both failures within one decoder attempt, even in a clipped log.
        if (log_line_starts(line, (size_t)(end-line), "[movie] VP9 format="))
            transfer_failed = sdk_failed = setup_refused = sw_retry = ram_retry = false;
        if (log_line_starts(line,(size_t)(end-line),"[movie] VP9 software retry after hardware FA66F")) sw_retry=true;
        if (log_line_starts(line,(size_t)(end-line),"[movie] VP9 SDK RAM selected")) ram_retry=true;
        if (log_line_starts(line, (size_t)(end-line), "[movie] VP9 transfer failed")) {
            transfer_failed = true;
            sdk_failed = false;
            setup_refused = (size_t)(end-line) == sizeof setup-1 && !memcmp(line, setup, sizeof setup-1);
        }
        if (log_line_starts(line, (size_t)(end-line), "[movie] VP9 SDK output FA66F")) sdk_failed = true;
        line = end + 1;
    }
    if (sw_retry && last && !strncmp(last,"no-start\n",9))
        return "VP9 retry stalled. Try a Switch 1 host or use LayeredFS.";
    if (ram_retry && sdk_failed && last && !strncmp(last,"no-start\n",9))
        return "VP9 output failed (FA66F). Retry Direct for software decoding.";
    if (setup_refused && sdk_failed && last && !strncmp(last, "no-start\n", 9))
        return "VP9 failed (200F3, FA66F). Try a Switch 1 host or use LayeredFS.";
    if (transfer_failed && (!last || (strncmp(last, "read-error\n", 11) &&
                                     strncmp(last, "released\n", 9) && strncmp(last, "started\n", 8))))
        return sw_retry ? "VP9 software retry failed. Try a Switch 1 host or LayeredFS." :
                          "VP9 hardware transfer failed. Check [movie] or try a Switch 1 host.";
    if (sdk_failed && last && !strncmp(last, "no-start\n", 9))
        return "VP9 output failed (FA66F). Retry Direct once on the same host.";
    if (failed_vp9 && (!last || strncmp(last, "read-error\n", 11)))
        return "Software VP9 decoding failed. See the [movie] entry for the last step.";
    if (copied_vp9 && last && !strncmp(last, "no-start\n", 9))
        return "A VP9 frame reached the player. No AudioOut start observed.";
    if (ended_movie && (!last || !strncmp(last, "no-start\n", 9) ||
                         !strncmp(last, "observing\n", 10) || !strncmp(last, "released\n", 9) ||
                         !strncmp(last, "started\n", 8)))
        return "VP9 first frame failed (FA66F). Direct requested an early end to the movie.";
    if (last) {
        static const struct { const char *key, *note; } notes[] = {
            {"read-error", "A RomFS read failed or returned fewer bytes than requested."},
            {"start-error", "AudioOut returned an error on start. Check the first result and error count."},
            {"placeholder", "The movie fallback copied a dark frame. This does not confirm playback."},
            {"append-pending", "Audio buffer submitted. No return observed while frames continued."},
            {"append-rejected", "AudioOut rejected the submitted buffers. No start observed."},
            {"no-start", "Audio buffer accepted. No AudioOut start observed while frames continued."}
        };
        const size_t n = strcspn(last, "\n");
        for (size_t i = 0; i < sizeof notes / sizeof *notes; ++i)
            if (n == strlen(notes[i].key) && !memcmp(last, notes[i].key, n)) return notes[i].note;
        return NULL;
    }
    const char *video=strstr(log->text,"[call] _ZN5movie12VideoDecoder");
    const char *audio=video ? strstr(video,"[call] _ZN2nn5audio19OpenDefaultAudioOut") : NULL;
    const char *append=audio ? strstr(audio,"[call] _ZN2nn5audio20AppendAudioOutBuffer") : NULL;
    if (!append || strstr(log->text,"[call] _ZN2nn5audio13StartAudioOut") ||
        strstr(append,"\n[call] ")) return NULL;
    const char *frames=strstr(append,"\n[nvn] 256 pictures shown in ");
    if (!frames || !strstr(frames+1,"\n[nvn] 256 pictures shown in ")) return NULL;
    return "Frames submitted after a video audio buffer request. No AudioOut start recorded.";
}

bool iz_diagnostic_profile_failure(const IzDiagnosticLog *log) {
    if (!log || !log->text || log->tail_unavailable) return false;
    static const char applet[] = "[ipc] appletOE (handle ", account[] = "[ipc] acc:u0 (handle ";
    static const char lookup[] = "[call] _ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE, from ";
    static const char restored[] = "[applet] restored the verified launch profile after result 0x480";
    static const char reason[] = "[applet] the SDK reports why the game ends (result ";
    static const char profile_reason[] = "[applet] the SDK reports why the game ends (result 60a): kept from the system";
    static const char breaking[] = "[svc] Break: the result given is ";
    static const char profile_break[] = "[svc] Break: the result given is 60a";
    size_t read_user = 0, unavailable = 0, row = 1;
    bool rejected = false, reported = false;
    for (const char *line = log->text; *line; ++row) {
        const size_t length = strcspn(line, "\n");
        if (profile_ipc_reply(line, length, applet, "command 1: kernel 0, result 480, from ")) {
            unavailable = row;
            rejected = reported = false;
        } else if (log_line_starts(line, length, lookup)) {
            read_user = row;
        } else if (log_line_starts(line, length, restored) ||
                   profile_ipc_reply(line, length, applet, "command 1: kernel 0, result 0, from ")) {
            read_user = unavailable = 0;
            rejected = reported = false;
        } else if (profile_ipc_reply(line, length, account, "command 5: kernel 0, result 60a, from ")) {
            // Older runtimes can write the function trace just before or after its IPC result.
            const size_t distance = read_user > unavailable ? read_user - unavailable : unavailable - read_user;
            rejected = read_user && unavailable && distance <= 8;
            reported = false;
        } else if (log_line_starts(line, length, reason)) {
            reported = rejected && length == sizeof profile_reason - 1 && !memcmp(line, profile_reason, length);
        } else if (rejected && log_line_starts(line, length, breaking)) {
            return reported && length == sizeof profile_break - 1 && !memcmp(line, profile_break, length);
        }
        line += length + (line[length] == '\n');
    }
    return false;
}

bool iz_read_diagnostic_log(const char *path, IzDiagnosticLog *log, const char **error) {
    FILE *file = fopen(path, "rb");
    if (!file) {
        *error = errno == ENOENT ? "This log has not been created yet." : "Could not open the log on the SD card.";
        return false;
    }
    const char *reason = "Could not read the log on the SD card.";
    char *data = malloc(DIAGNOSTIC_LOG_LIMIT + 1);
    if (!data) {
        reason = "Not enough memory to open this log.";
        goto fail;
    }
    const off_t size = fseeko(file, 0, SEEK_END) ? -1 : ftello(file);
    if (!size) {
        reason = "This log is empty.";
        goto fail;
    }

    const off_t offset = size > DIAGNOSTIC_LOG_LIMIT ? size - DIAGNOSTIC_LOG_LIMIT : 0;
    size_t length = 0;
    int before = '\n';
    bool tail_unavailable = true;
    if (size > 0 && !fseeko(file, offset ? offset - 1 : 0, SEEK_SET)) {
        before = offset ? fgetc(file) : '\n';
        length = (size_t)(size - offset);
        tail_unavailable = before == EOF || fread(data, 1, length, file) != length;
    }
    if (tail_unavailable) {
        /* Reopen to read sequentially when seeking or reading the end fails. */
        fclose(file);
        file = fopen(path, "rb");
        if (!file) goto fail;
        length = fread(data, 1, DIAGNOSTIC_LOG_LIMIT, file);
        if (!length) {
            if (feof(file)) reason = "This log is empty.";
            goto fail;
        }
    }
    fclose(file);

    size_t start = 0;
    if (!tail_unavailable && before == '\r' && data[0] == '\n') {
        start = 1;  /* The CR of this separator fell outside the window. */
    } else if (!tail_unavailable && before != '\r' && before != '\n') {
        while (start < length && ((unsigned char)data[start] & 0xc0) == 0x80) ++start;
        size_t next = start;
        while (next < length && data[next] != '\r' && data[next] != '\n') ++next;
        if (next < length) {
            if (data[next++] == '\r' && next < length && data[next] == '\n') ++next;
            if (next < length) start = next;  /* Keep a single clipped line when it is all we have. */
        }
    }
    size_t used = 0, lines = 1, width = 0, longest = 0;
    for (size_t i = start; i < length; ++i) {
        unsigned char c = (unsigned char)data[i];
        if (c == '\r') {
            if (i + 1 < length && data[i + 1] == '\n') ++i;
            c = '\n';
        }
        if (c == '\n') {
            if (i + 1 < length) ++lines;
            if (width > longest) longest = width;
            width = 0;
        } else {
            if (c < ' ' || c == 127) c = ' ';
            ++width;
        }
        data[used++] = (char)c;
    }
    data[used] = '\0';
    *log = (IzDiagnosticLog){.text = data, .lines = lines, .longest_line = width > longest ? width : longest,
        .cropped = !tail_unavailable && offset != 0, .tail_unavailable = tail_unavailable};
    return true;

fail:
    if (file) fclose(file);
    free(data);
    *error = reason;
    return false;
}

static void measure_log(IzDiagnosticLog *log) {
    size_t width = 0;
    log->lines = 1;
    log->longest_line = 0;
    for (const char *p = log->text; *p; ++p) {
        if (*p == '\n') { if (p[1]) ++log->lines; width = 0; }
        else if (++width > log->longest_line) log->longest_line = width;
    }
}

bool iz_read_last_launch_log(const char *path, IzDiagnosticLog *log, const char **error) {
    if (!iz_read_diagnostic_log(path, log, error)) return false;
    if (log->cropped || log->tail_unavailable || strncmp(log->text, "Attempt ", 8)) return true;

    // Older reports could end with a neighbouring process sample after an explicit refusal.
    // The writer puts request, outcome and sample in the last three lines, after all mods.
    char *request = NULL, *outcome = NULL, *sample = NULL;
    for (char *line = log->text; line && *line;) {
        request = outcome;
        outcome = sample;
        sample = line;
        char *end = strchr(line, '\n');
        line = end ? end + 1 : NULL;
    }
    static const char refused[] = "Horizon declined the launch request.\n";
    static const char pid[] = "Host sample: PID ";
    if (request && !strncmp(request, refused, sizeof refused - 1) &&
        !strncmp(sample, pid, sizeof pid - 1) &&
        (!strncmp(outcome, "The host ", 9) || !strncmp(outcome, "Game outcome unconfirmed.", 25))) {
        *outcome = '\0';
        measure_log(log);
    }
    return true;
}

bool iz_append_diagnostic_note(IzDiagnosticLog *log, const char *note) {
    if (!log || !log->text || !note || !*note || log->cropped || log->tail_unavailable) return false;
    const size_t have = strlen(log->text), extra = strlen(note);
    if (have >= DIAGNOSTIC_LOG_LIMIT || extra >= DIAGNOSTIC_LOG_LIMIT - have) return false;
    size_t pos = have;
    char *text = realloc(log->text, have + extra + 2);
    if (!text) return false;
    if (pos && text[pos-1] != '\n') text[pos++] = '\n';
    memcpy(text + pos, note, extra + 1);
    log->text = text;
    measure_log(log);
    return true;
}

// Read-only local play diagnostics. Inspect complete result records only.
// Game paths, command arguments, addresses and arbitrary log text are not
// evidence of an error and must not be copied into the comparison report.
const char *iz_wireless_note(const IzDiagnosticLog *log) {
    if (!log || !log->text || log->tail_unavailable) return NULL;
    const char *line=log->text;
    while (*line) {
        const char *end=strchr(line,'\n');
        if (!end) break;
        size_t len=(size_t)(end-line);
        if (len && line[len-1]=='\r') --len;
        if (len>0 && len<512) {
            char record[512];
            memcpy(record,line,len);
            record[len]=0;
            const bool wireless=log_line_starts(record,len,"[ipc] ldn:u (handle ") ||
                                log_line_starts(record,len,"[ipc] ldn:s (handle ");
            const bool applet=log_line_starts(record,len,"[applet] the SDK reports why the game ends (result ");
            const char *digits=wireless ? strstr(record,": kernel 0, result ") :
                               applet ? strstr(record,"(result ") : NULL;
            if (digits) {
                digits+=wireless?strlen(": kernel 0, result "):strlen("(result ");
                size_t n=strspn(digits,"0123456789ABCDEFabcdef");
                if (n && n<=8 && (wireless?(digits[n]==',' || !digits[n]):digits[n]==')') &&
                    strtoul(digits,NULL,16)==((97u<<9)|203u)) return "2203-0097 in game log. See Diagnostics / Local wireless play.";
            }
            if (!strcmp(record,"[error] 2203-0097") || !strcmp(record,"Error Code: 2203-0097"))
                return "2203-0097 in game log. See Diagnostics / Local wireless play.";
        }
        line=end+1;
    }
    return NULL;
}

bool iz_wireless_report(IzDiagnosticLog *log,uint64_t title,uint64_t host,const char *version) {
    const char *result=iz_wireless_note(log) ? "Game log contains 2203-0097 (local wireless play)." :
        !log->text ? "No readable Direct game log." :
        log->tail_unavailable || log->cropped ? "Incomplete game log. Local play status unknown." :
        "No 2203-0097 record found. A successful connection is not confirmed.";
    char game[24]="Unknown",owner[24]="Unknown",build[40]="Unknown";
    if (title) snprintf(game,sizeof game,"%016llX",(unsigned long long)title);
    if (host) snprintf(owner,sizeof owner,"%016llX",(unsigned long long)host);
    if (version && *version) {
        size_t n=strnlen(version,sizeof build);
        if (n<sizeof build && strspn(version,"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.+-_ ")==n)
            memcpy(build,version,n+1);
    }
    char *report=malloc(1024);
    if (!report) return false;
    int n=snprintf(report,1024,
        "%s\n\nSelected game    %s\nLibrary version  %s\nCurrent host     %s\n\n"
        "On both consoles\n"
        "1. Compare game IDs and the enabled update in Game content.\n"
        "2. Use the same host title for this test. Check Current host above.\n"
        "3. Choose local wireless in the game. Create a room, then join it.\n"
        "4. If joining fails, close the room and retry with the other console hosting.\n\n"
        "This report reads the local log only. It cannot verify the other console.\n"
        "The current host and library entry may differ from the last run.\n",
        result,game,build,owner);
    if (n<0 || n>=1024) { free(report); return false; }
    free(log->text);
    *log=(IzDiagnosticLog){.text=report};
    measure_log(log);
    return true;
}

static bool copy_log(const char *source, const char *view, int fd) {
    FILE *out = fdopen(fd, "wb");
    if (!out) {
        close(fd);
        return false;
    }
    FILE *in = source ? fopen(source, "rb") : NULL;
    bool ok = in != NULL;
    if (view) {
        const size_t length = strlen(view);
        ok = length && length <= DIAGNOSTIC_LOG_LIMIT && fwrite(view, 1, length, out) == length;
    }
    unsigned char buffer[8192];
    while (in && ok) {
        const size_t count = fread(buffer, 1, sizeof(buffer), in);
        ok = !ferror(in) && fwrite(buffer, 1, count, out) == count;
        if (count < sizeof(buffer)) break;
    }
    if (in) fclose(in);
    if (ok) ok = !fflush(out) && !fsync(fd);
    if (fclose(out)) ok = false;
    return ok;
}

static bool export_log(const char *source, const char *view, const char *directory, const char *title,
                       const char *kind, char name[IZ_LOG_EXPORT_NAME_CAP]) {
    struct stat status;
    if (mkdir(directory, 0777) &&
        (errno != EEXIST || lstat(directory, &status) || !S_ISDIR(status.st_mode))) return false;

    char safe_title[65];
    size_t length = strnlen(title, sizeof(safe_title) - 1);
    while (length && ((unsigned char)title[length] & 0xc0) == 0x80) --length;
    for (size_t i = 0; i < length; ++i) {
        const unsigned char c = (unsigned char)title[i];
        safe_title[i] = c < 32 || c == 127 || strchr("<>:\"/\\|?*", c) ? '_' : (char)c;
    }
    while (length && (safe_title[length - 1] == ' ' || safe_title[length - 1] == '.')) --length;
    safe_title[length] = '\0';

    const time_t now = time(NULL);
    struct tm utc;
    char timestamp[24];
    if (!gmtime_r(&now, &utc) || !strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H%M%SZ", &utc))
        return false;
    for (unsigned i = 1; i <= 999; ++i) {
        char label[IZ_LOG_EXPORT_NAME_CAP], target[512], temp[512];
        const int count = snprintf(label, sizeof(label), "%s - %s - %s-%03u.txt",
                                   length ? safe_title : "Game", kind, timestamp, i);
        if (count < 0 || count >= (int)sizeof(label)) return false;
        const int final_size = snprintf(target, sizeof(target), "%s/%s", directory, label);
        const int temp_size = snprintf(temp, sizeof(temp), "%s/.%s.tmp", directory, label);
        if (final_size < 0 || final_size >= (int)sizeof(target) || temp_size < 0 || temp_size >= (int)sizeof(temp))
            return false;
        const int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            return false;
        }
        /* An exclusive temporary name serializes exports to the same destination. */
        const bool exists = !lstat(target, &status);
        if (exists || errno != ENOENT) {
            close(fd);
            unlink(temp);
            if (exists) continue;
            return false;
        }
        if (copy_log(source, view, fd) && !rename(temp, target)) {
            strcpy(name, label);
            return true;
        }
        unlink(temp);
        return false;
    }
    return false;
}

bool iz_export_diagnostic_log(const char *source, const char *directory, const char *title,
                              const char *kind, char name[IZ_LOG_EXPORT_NAME_CAP]) {
    return export_log(source, NULL, directory, title, kind, name);
}

bool iz_export_diagnostic_view(const IzDiagnosticLog *log, const char *directory, const char *title,
                               const char *kind, char name[IZ_LOG_EXPORT_NAME_CAP]) {
    return log && log->text && !log->cropped && !log->tail_unavailable &&
           export_log(NULL, log->text, directory, title, kind, name);
}
