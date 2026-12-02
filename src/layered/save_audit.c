// SPDX-License-Identifier: GPL-2.0-or-later
#include "save_audit.h"
#include <switch.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Bounds are deliberate: failure to capture the complete tree is an audit
 * error, never a partial baseline reported as unchanged. */
enum { AUDIT_SAVES = 128, AUDIT_ENTRIES = 16384, AUDIT_DEPTH = 32, AUDIT_PATH = 0x301 };
typedef struct {
    FILE *output;
    uint64_t entries, bytes;
    char *error;
    size_t capacity;
    unsigned char buffer[0x10000];
} Audit;

static bool fail(Audit *a, const char *format, ...) {
    va_list args;
    va_start(args, format);
    if (a->capacity) vsnprintf(a->error, a->capacity, format, args);
    va_end(args);
    return false;
}

static bool path_for(char *out, size_t size, const char *slot, uint64_t attempt, const char *part) {
    if (!slot || strncmp(slot, "sdmc:/", 6) || !attempt || strpbrk(slot, "\t\r\n\\")) return false;
    for (const char *p = slot + 6; *p;) {
        const size_t n = strcspn(p, "/");
        if (!n || (n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) return false;
        p += n;
        if (*p) ++p;
    }
    const int n = snprintf(out, size, "%s/.brerun-donor-%016llx-%s.tsv", slot,
                           (unsigned long long)attempt, part);
    return n >= 0 && (size_t)n < size;
}

static int save_order(const void *pa, const void *pb) {
    const FsSaveDataInfo *a = pa, *b = pb;
#define COMPARE(field) do { if (a->field < b->field) return -1; if (a->field > b->field) return 1; } while (0)
    COMPARE(application_id); COMPARE(save_data_space_id); COMPARE(save_data_type);
    COMPARE(uid.uid[1]); COMPARE(uid.uid[0]); COMPARE(save_data_rank); COMPARE(save_data_index);
    COMPARE(system_save_data_id); COMPARE(save_data_id);
#undef COMPARE
    return 0;
}

static bool list_saves(Audit *a, uint64_t donor, FsSaveDataInfo *saves, size_t *count) {
    FsSaveDataInfoReader reader;
    Result rc = fsOpenSaveDataInfoReader(&reader, FsSaveDataSpaceId_User);
    if (R_FAILED(rc)) return fail(a, "Cannot enumerate donor User-space saves (0x%x).", rc);
    bool ok = true;
    *count = 0;
    for (;;) {
        FsSaveDataInfo batch[8];
        s64 received = 0;
        rc = fsSaveDataInfoReaderRead(&reader, batch, 8, &received);
        if (R_FAILED(rc) || received < 0 || received > 8) {
            ok = fail(a, "Cannot finish enumerating donor saves (0x%x).", rc); break;
        }
        if (!received) break;
        for (s64 i = 0; i < received; ++i) {
            if ((batch[i].application_id & ~UINT64_C(0xfff)) != (donor & ~UINT64_C(0xfff))) continue;
            if (*count == AUDIT_SAVES) {
                ok = fail(a, "Too many donor saves for a complete audit."); break;
            }
            saves[(*count)++] = batch[i];
        }
        if (!ok) break;
    }
    fsSaveDataInfoReaderClose(&reader);
    if (!ok) return false;
    qsort(saves, *count, sizeof *saves, save_order);
    for (size_t i = 1; i < *count; ++i)
        if (!save_order(saves + i - 1, saves + i)) return fail(a, "Duplicate donor save identity in the system list.");
    return true;
}

static void hex(FILE *file, const unsigned char *data, size_t size) {
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < size; ++i) {
        fputc(digits[data[i] >> 4], file);
        fputc(digits[data[i] & 15], file);
    }
}

static bool hash_file(Audit *a, FsFileSystem *fs, const char *path, s64 expected) {
    FsFile file;
    Result rc = fsFsOpenFile(fs, path, FsOpenMode_Read, &file);
    if (R_FAILED(rc)) return fail(a, "Cannot read donor save file %.160s (0x%x).", path, rc);
    s64 size = -1, final_size = -1;
    rc = fsFileGetSize(&file, &size);
    bool ok = R_SUCCEEDED(rc) && size >= 0 && size == expected;
    if (!ok) fail(a, "Donor save file size changed or could not be read: %.160s (0x%x).", path, rc);
    Sha256Context sha;
    sha256ContextCreate(&sha);
    for (s64 offset = 0; ok && offset < size;) {
        const u64 requested = (u64)(size - offset) < sizeof a->buffer ? (u64)(size - offset) : sizeof a->buffer;
        u64 received = 0;
        rc = fsFileRead(&file, offset, a->buffer, requested, FsReadOption_None, &received);
        if (R_FAILED(rc) || received != requested) {
            ok = fail(a, "Incomplete donor save read: %.160s (0x%x).", path, rc); break;
        }
        sha256ContextUpdate(&sha, a->buffer, (size_t)received);
        offset += (s64)received;
    }
    if (ok) {
        rc = fsFileGetSize(&file, &final_size);
        if (R_FAILED(rc) || final_size != size)
            ok = fail(a, "Donor save changed while being audited: %.160s.", path);
    }
    fsFileClose(&file);
    if (!ok) return false;
    unsigned char digest[32];
    sha256ContextGetHash(&sha, digest);
    if ((uint64_t)size > UINT64_MAX - a->bytes) return fail(a, "Donor audit byte count overflow.");
    a->bytes += (uint64_t)size;
    fprintf(a->output, "F\t%llu\t", (unsigned long long)size);
    hex(a->output, digest, sizeof digest);
    fputc('\t', a->output);
    hex(a->output, (const unsigned char *)path, strlen(path));
    fputc('\n', a->output);
    return !ferror(a->output) || fail(a, "Cannot write donor audit to microSD.");
}

static int entry_order(const void *pa, const void *pb) {
    const FsDirectoryEntry *a = pa, *b = pb;
    return strcmp(a->name, b->name);
}

static bool walk(Audit *a, FsFileSystem *fs, const char *path, unsigned depth) {
    if (depth > AUDIT_DEPTH) return fail(a, "Donor save directory nesting exceeds the audit limit.");
    FsDir directory;
    Result rc = fsFsOpenDirectory(fs, path, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &directory);
    if (R_FAILED(rc)) return fail(a, "Cannot read donor save directory %.160s (0x%x).", path, rc);
    FsDirectoryEntry *entries = NULL;
    size_t count = 0, allocated = 0;
    bool ok = true;
    for (;;) {
        FsDirectoryEntry batch[8];
        s64 received = 0;
        rc = fsDirRead(&directory, &received, 8, batch);
        if (R_FAILED(rc) || received < 0 || received > 8) {
            ok = fail(a, "Cannot enumerate donor save directory %.160s (0x%x).", path, rc); break;
        }
        if (!received) break;
        if ((uint64_t)received > AUDIT_ENTRIES - a->entries) {
            ok = fail(a, "Donor save has too many entries for a complete audit."); break;
        }
        a->entries += (uint64_t)received;
        if (count + (size_t)received > allocated) {
            size_t next = allocated ? allocated * 2 : 16;
            if (next > AUDIT_ENTRIES) next = AUDIT_ENTRIES;
            FsDirectoryEntry *grown = realloc(entries, next * sizeof *entries);
            if (!grown) { ok = fail(a, "Not enough memory to audit the donor's full save tree."); break; }
            entries = grown; allocated = next;
        }
        for (s64 i = 0; i < received; ++i) {
            if (!memchr(batch[i].name, 0, sizeof batch[i].name) || !batch[i].name[0] ||
                strchr(batch[i].name, '/') || strchr(batch[i].name, '\\') ||
                !strcmp(batch[i].name, ".") || !strcmp(batch[i].name, "..") ||
                (batch[i].type != FsDirEntryType_File && batch[i].type != FsDirEntryType_Dir)) {
                ok = fail(a, "Invalid entry in donor save directory %.160s.", path); break;
            }
            entries[count++] = batch[i];
        }
        if (!ok) break;
    }
    fsDirClose(&directory);
    if (ok && count > 1) qsort(entries, count, sizeof *entries, entry_order);
    for (size_t i = 0; ok && i < count; ++i) {
        if (i && !strcmp(entries[i - 1].name, entries[i].name)) {
            ok = fail(a, "Duplicate entry in donor save directory %.160s.", path); break;
        }
        char child[AUDIT_PATH];
        const int length = snprintf(child, sizeof child, "%s%s%s", path, !strcmp(path, "/") ? "" : "/", entries[i].name);
        if (length < 0 || (size_t)length >= sizeof child) {
            ok = fail(a, "A donor save path exceeds the audit limit."); break;
        }
        if (entries[i].type == FsDirEntryType_File) ok = hash_file(a, fs, child, entries[i].file_size);
        else {
            fputs("D\t", a->output);
            hex(a->output, (const unsigned char *)child, strlen(child));
            fputc('\n', a->output);
            ok = !ferror(a->output) ? walk(a, fs, child, depth + 1)
                                   : fail(a, "Cannot write donor audit directories to microSD.");
        }
    }
    free(entries);
    return ok;
}

static bool snapshot(Audit *a, const char *path, uint64_t donor, uint64_t attempt) {
    struct stat status;
    if (!lstat(path, &status) || errno != ENOENT) return fail(a, "Donor audit evidence already exists or cannot be checked: %.160s.", path);
    char pending[640];
    if (snprintf(pending, sizeof pending, "%s.tmp", path) >= (int)sizeof pending)
        return fail(a, "Donor audit path is too long.");
    int fd = open(pending, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return fail(a, "Cannot create donor audit on microSD (errno %d).", errno);
    a->output = fdopen(fd, "wb");
    if (!a->output) { close(fd); return fail(a, "Cannot open the donor audit stream."); }
    FsSaveDataInfo *saves = calloc(AUDIT_SAVES, sizeof *saves);
    size_t count = 0;
    bool ok = saves && list_saves(a, donor, saves, &count);
    if (!saves) fail(a, "Not enough memory to audit donor saves.");
    if (ok) fprintf(a->output, "BRERUN-DONOR-SAVE-AUDIT\t1\nDONOR\t%016llx\nATTEMPT\t%016llx\nSCOPE\tUSER-SPACE-LOGICAL-FILES\nSAVES\t%zu\n",
                     (unsigned long long)donor, (unsigned long long)attempt, count);
    for (size_t i = 0; ok && i < count; ++i) {
        const FsSaveDataInfo *info = saves + i;
        fprintf(a->output, "SAVE\t%016llx\t%016llx\t%u\t%u\t%016llx%016llx\t%u\t%u\t%016llx\n",
                (unsigned long long)info->application_id, (unsigned long long)info->save_data_id,
                info->save_data_space_id, info->save_data_type,
                (unsigned long long)info->uid.uid[1], (unsigned long long)info->uid.uid[0],
                info->save_data_rank, info->save_data_index, (unsigned long long)info->system_save_data_id);
        FsSaveDataAttribute attr = {0};
        attr.application_id = info->application_id;
        attr.uid = info->uid;
        attr.system_save_data_id = info->system_save_data_id;
        attr.save_data_type = info->save_data_type;
        attr.save_data_rank = info->save_data_rank;
        attr.save_data_index = info->save_data_index;
        FsFileSystem fs;
        const Result rc = fsOpenReadOnlySaveDataFileSystem(&fs, (FsSaveDataSpaceId)info->save_data_space_id, &attr);
        if (R_FAILED(rc)) {
            ok = fail(a, "Cannot open donor save %016llx read-only (type %u, 0x%x).",
                      (unsigned long long)info->save_data_id, info->save_data_type, rc); break;
        }
        ok = walk(a, &fs, "/", 0);
        fsFsClose(&fs);
        fputs("ENDSAVE\n", a->output);
    }
    free(saves);
    if (ok) fprintf(a->output, "END\t%llu\t%llu\n", (unsigned long long)a->entries, (unsigned long long)a->bytes);
    if (ferror(a->output) || fflush(a->output) || fsync(fileno(a->output))) {
        if (ok) fail(a, "Cannot flush complete donor audit to microSD.");
        ok = false;
    }
    if (fclose(a->output)) {
        if (ok) fail(a, "Cannot close the complete donor audit on microSD.");
        ok = false;
    }
    a->output = NULL;
    if (ok && rename(pending, path)) ok = fail(a, "Cannot finalize donor audit on microSD (errno %d).", errno);
    /* A failed capture retains .tmp evidence; it never becomes the baseline. */
    return ok;
}

bool iz_donor_save_audit_before(const char *slot, uint64_t donor, uint64_t attempt, char *error, size_t capacity) {
    if (capacity) error[0] = 0;
    Audit *audit = calloc(1, sizeof *audit);
    if (!audit) { if (capacity) snprintf(error, capacity, "Not enough memory to audit donor saves."); return false; }
    audit->error = error; audit->capacity = capacity;
    char before[600];
    bool ok = donor && path_for(before, sizeof before, slot, attempt, "before");
    if (!ok) fail(audit, "Invalid donor save audit identity or microSD path.");
    else ok = snapshot(audit, before, donor, attempt);
    free(audit);
    return ok;
}

static bool complete_file(Audit *a, FILE *file, uint64_t donor, uint64_t attempt) {
    char expected[128], actual[128];
    const int n = snprintf(expected, sizeof expected, "BRERUN-DONOR-SAVE-AUDIT\t1\nDONOR\t%016llx\nATTEMPT\t%016llx\n",
                           (unsigned long long)donor, (unsigned long long)attempt);
    if (n <= 0 || n >= (int)sizeof expected || fread(actual, 1, (size_t)n, file) != (size_t)n || memcmp(actual, expected, (size_t)n))
        return fail(a, "Donor audit evidence has a mismatched identity or header.");
    if (fseek(file, 0, SEEK_END)) return fail(a, "Cannot check donor audit completeness.");
    const long length = ftell(file);
    if (length < 0) return fail(a, "Cannot read donor audit size.");
    const size_t tail = (unsigned long)length < sizeof actual - 1 ? (size_t)length : sizeof actual - 1;
    if (fseek(file, length - (long)tail, SEEK_SET) || fread(actual, 1, tail, file) != tail)
        return fail(a, "Cannot read the donor audit footer.");
    actual[tail] = 0;
    const char *footer = strstr(actual, "\nEND\t");
    if (!footer || footer[1 + strcspn(footer + 1, "\n")] != '\n' || footer[2 + strcspn(footer + 1, "\n")])
        return fail(a, "Donor audit evidence is incomplete.");
    rewind(file);
    return true;
}

IzDonorAuditResult iz_donor_save_audit_after(const char *slot, uint64_t donor, uint64_t attempt, char *detail, size_t capacity) {
    if (capacity) detail[0] = 0;
    Audit *audit = calloc(1, sizeof *audit);
    if (!audit) { if (capacity) snprintf(detail, capacity, "Not enough memory to audit donor saves."); return IZ_DONOR_AUDIT_ERROR; }
    audit->error = detail; audit->capacity = capacity;
    char before[600], after[600], report[600];
    bool ok = donor && path_for(before, sizeof before, slot, attempt, "before") &&
              path_for(after, sizeof after, slot, attempt, "after") && path_for(report, sizeof report, slot, attempt, "result");
    FILE *old = ok ? fopen(before, "rb") : NULL;
    if (!old) { fail(audit, "The original donor audit baseline is missing or unreadable; comparison unavailable."); ok = false; }
    if (ok) ok = complete_file(audit, old, donor, attempt);
    struct stat status;
    if (ok && lstat(after, &status)) {
        if (errno == ENOENT) ok = snapshot(audit, after, donor, attempt);
        else ok = fail(audit, "Cannot check the donor audit result on microSD.");
    } else if (ok && !S_ISREG(status.st_mode)) ok = fail(audit, "Donor audit result is not a regular file.");
    FILE *now = ok ? fopen(after, "rb") : NULL;
    if (ok && !now) ok = fail(audit, "Cannot read the completed donor audit result.");
    if (ok) ok = complete_file(audit, now, donor, attempt);
    bool same = true;
    while (ok) {
        unsigned char other[4096];
        const size_t previous = fread(audit->buffer, 1, sizeof other, old);
        const size_t current = fread(other, 1, sizeof other, now);
        if (ferror(old) || ferror(now)) { ok = fail(audit, "Cannot compare the complete donor audit files."); break; }
        if (previous != current || memcmp(audit->buffer, other, previous)) same = false;
        if (!previous && !current) break;
    }
    if (old && fclose(old)) ok = fail(audit, "Cannot close donor audit baseline.");
    if (now && fclose(now)) ok = fail(audit, "Cannot close donor audit result.");
    const IzDonorAuditResult result = !ok ? IZ_DONOR_AUDIT_ERROR : same ? IZ_DONOR_AUDIT_SAME : IZ_DONOR_AUDIT_CHANGED;
    if (ok && capacity) snprintf(detail, capacity, "%s: donor User-space save identities, directories and file bytes %s. Raw save images/journals were not compared.",
                                same ? "SAME" : "CHANGED", same ? "match the pre-launch baseline" : "differ from the pre-launch baseline");
    /* Best-effort summary is additional evidence. The two immutable manifests
       are authoritative; an earlier report is never overwritten on recovery. */
    if (path_for(report, sizeof report, slot, attempt, "result")) {
        int fd = open(report, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd >= 0) {
            FILE *file = fdopen(fd, "wb");
            if (file) {
                fprintf(file, "%s\n%s\n", result < 0 ? "ERROR" : same ? "SAME" : "CHANGED", capacity ? detail : "");
                fflush(file); fsync(fileno(file)); fclose(file);
            } else close(fd);
        }
    }
    free(audit);
    return result;
}
