// SPDX-License-Identifier: GPL-2.0-or-later
#define _DEFAULT_SOURCE
#include "save_audit_host/switch.h"
#include "../src/layered/save_audit.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static FsSaveDataInfo roster[3];
static size_t roster_count;
static int damage_record;
static int reversed, fail_open, fail_read, fail_flush;
static unsigned readonly_opens;
static const uint64_t donor = UINT64_C(0x0100001234567000);
static char detail[512];

Result fsOpenSaveDataInfoReader(FsSaveDataInfoReader *reader, FsSaveDataSpaceId space) {
    assert(space == FsSaveDataSpaceId_User); reader->cursor = 0; return 0;
}
Result fsSaveDataInfoReaderRead(FsSaveDataInfoReader *reader, FsSaveDataInfo *out, size_t max, s64 *count) {
    *count = 0;
    while (reader->cursor < roster_count && (size_t)*count < max) {
        out[(*count)++] = roster[reversed ? roster_count - 1 - reader->cursor : reader->cursor];
        ++reader->cursor;
    }
    return 0;
}
void fsSaveDataInfoReaderClose(FsSaveDataInfoReader *reader) { (void)reader; }
Result fsOpenReadOnlySaveDataFileSystem(FsFileSystem *fs, FsSaveDataSpaceId space, const FsSaveDataAttribute *attr) {
    assert(space == FsSaveDataSpaceId_User);
    ++readonly_opens;
    if (fail_open) return 0xbeef;
    for (unsigned i = 0; i < roster_count; ++i) {
        const FsSaveDataInfo *save = roster + i;
        if (save->application_id == attr->application_id && save->save_data_type == attr->save_data_type &&
            !memcmp(&save->uid, &attr->uid, sizeof save->uid) && save->save_data_rank == attr->save_data_rank &&
            save->save_data_index == attr->save_data_index && save->system_save_data_id == attr->system_save_data_id) {
            fs->index = i; return 0;
        }
    }
    return 0x202;
}
static void mapped(char *out, size_t capacity, const FsFileSystem *fs, const char *path) {
    assert(path[0] == '/' && !strstr(path, ".."));
    assert(snprintf(out, capacity, "donor-%u%s", fs->index, path) < (int)capacity);
}
Result fsFsOpenFile(FsFileSystem *fs, const char *path, unsigned mode, FsFile *file) {
    assert(mode == FsOpenMode_Read);
    char host[1200]; mapped(host, sizeof host, fs, path);
    file->file = fopen(host, "rb"); return file->file ? 0 : 0x202;
}
Result fsFileGetSize(FsFile *file, s64 *size) {
    struct stat status;
    if (fstat(fileno(file->file), &status)) return 0xbad;
    *size = status.st_size; return 0;
}
Result fsFileRead(FsFile *file, s64 offset, void *out, u64 size, unsigned option, u64 *received) {
    assert(option == FsReadOption_None);
    if (fseek(file->file, offset, SEEK_SET)) return 0xbad;
    *received = fread(out, 1, fail_read && size ? size - 1 : size, file->file);
    return ferror(file->file) ? 0xbad : 0;
}
void fsFileClose(FsFile *file) { assert(!fclose(file->file)); }
Result fsFsOpenDirectory(FsFileSystem *fs, const char *path, unsigned mode, FsDir *out) {
    assert(mode == (FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles));
    char host[1200]; mapped(host, sizeof host, fs, path);
    DIR *dir = opendir(host);
    if (!dir) return 0x202;
    memset(out, 0, sizeof *out);
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        FsDirectoryEntry *entries = realloc(out->entries, (out->count + 1) * sizeof *entries);
        assert(entries); out->entries = entries;
        FsDirectoryEntry *next = entries + out->count++;
        assert(strlen(entry->d_name) < sizeof next->name);
        strcpy(next->name, entry->d_name);
        char child[1600]; assert(snprintf(child, sizeof child, "%s/%s", host, entry->d_name) < (int)sizeof child);
        struct stat status; assert(!stat(child, &status));
        next->type = S_ISDIR(status.st_mode) ? FsDirEntryType_Dir : FsDirEntryType_File;
        next->file_size = status.st_size;
    }
    assert(!closedir(dir)); return 0;
}
Result fsDirRead(FsDir *dir, s64 *count, size_t max, FsDirectoryEntry *entries) {
    *count = 0;
    while (dir->cursor < dir->count && (size_t)*count < max) {
        entries[(*count)++] = dir->entries[reversed ? dir->count - 1 - dir->cursor : dir->cursor];
        ++dir->cursor;
    }
    return 0;
}
void fsDirClose(FsDir *dir) { free(dir->entries); }
void fsFsClose(FsFileSystem *fs) { (void)fs; }
int __real_fsync(int fd);
int __wrap_fsync(int fd) { if (fail_flush) { errno = ENOSPC; return -1; } return __real_fsync(fd); }

static void put(const char *path, const char *data) {
    FILE *f = fopen(path, "wb"); assert(f);
    assert(fwrite(data, 1, strlen(data), f) == strlen(data)); assert(!fclose(f));
}
int __real_rename(const char *, const char *);
int __wrap_rename(const char *from, const char *to) {
    int result = __real_rename(from, to);
    if (!result && damage_record) put(to, "interrupted");
    return result;
}
static void before(uint64_t attempt) {
    assert(iz_donor_save_audit_before("sdmc:/slot", donor, attempt, detail, sizeof detail));
}
static IzDonorAuditResult after(uint64_t attempt) {
    return iz_donor_save_audit_after("sdmc:/slot", donor, attempt, detail, sizeof detail);
}
static void evidence(char *out, size_t size, uint64_t attempt, const char *part) {
    assert(snprintf(out, size, "sdmc:/slot/.brerun-donor-%016llx-%s.tsv", (unsigned long long)attempt, part) < (int)size);
}
int main(void) {
    assert(!mkdir("sdmc:", 0700)); assert(!mkdir("sdmc:/slot", 0700));
    assert(!mkdir("donor-0", 0700)); assert(!mkdir("donor-1", 0700)); assert(!mkdir("donor-2", 0700));
    assert(!mkdir("donor-0/nested", 0700)); assert(!mkdir("donor-0/empty", 0700));
    put("donor-0/z", "account"); put("donor-0/a", "first"); put("donor-0/nested/tab\tfile\n", "nested");
    put("donor-1/device", "device");
    roster_count = 2;
    roster[0] = (FsSaveDataInfo){.application_id = donor, .save_data_id = 100, .save_data_space_id = 1,
        .save_data_type = 1, .uid = {{42, 84}}};
    roster[1] = (FsSaveDataInfo){.application_id = donor, .save_data_id = 200, .save_data_space_id = 1, .save_data_type = 3};
    before(1); reversed = 1; assert(after(1) == IZ_DONOR_AUDIT_SAME);
    assert(!iz_donor_save_audit_before("sdmc:/slot", donor, 1, detail, sizeof detail));
    before(2); put("donor-0/z", "ACCount"); assert(after(2) == IZ_DONOR_AUDIT_CHANGED);
    assert(after(1) == IZ_DONOR_AUDIT_SAME); // immutable captured evidence on resumed recovery
    before(3); put("donor-1/device", "DEVICE"); assert(after(3) == IZ_DONOR_AUDIT_CHANGED);
    before(4); put("donor-0/new", "new"); assert(after(4) == IZ_DONOR_AUDIT_CHANGED);
    before(5); assert(!unlink("donor-0/a")); assert(after(5) == IZ_DONOR_AUDIT_CHANGED);
    before(6); roster[0].uid.uid[0]++; assert(after(6) == IZ_DONOR_AUDIT_CHANGED);
    before(7); roster[2] = roster[0]; roster[2].save_data_id = 300; roster[2].uid.uid[0]++; roster_count++;
    assert(after(7) == IZ_DONOR_AUDIT_EMPTY_ACCOUNT);
    assert(strstr(detail,"new empty account save") && strstr(detail,"previous donor save identities"));
    fail_open = 1; assert(!iz_donor_save_audit_before("sdmc:/slot", donor, 8, detail, sizeof detail)); fail_open = 0;
    assert(strstr(detail, "read-only"));
    before(9); fail_read = 1; assert(after(9) == IZ_DONOR_AUDIT_ERROR); fail_read = 0;
    assert(after(9)==IZ_DONOR_AUDIT_SAME);
    struct stat partial;
    assert(!stat("sdmc:/slot/.brerun-donor-0000000000000009-after.tsv.tmp", &partial) && partial.st_size>0);
    assert(after(999) == IZ_DONOR_AUDIT_ERROR);
    before(10); char path[512]; evidence(path, sizeof path, 10, "before"); put(path, "partial");
    assert(after(10) == IZ_DONOR_AUDIT_ERROR);
    fail_flush = 1; assert(!iz_donor_save_audit_before("sdmc:/slot", donor, 11, detail, sizeof detail)); fail_flush = 0;
    evidence(path, sizeof path, 11, "before"); assert(access(path, F_OK) != 0);
    roster_count = 0; before(12); assert(after(12) == IZ_DONOR_AUDIT_SAME);
    before(13); roster_count = 2; assert(after(13) == IZ_DONOR_AUDIT_CHANGED);
    assert(!iz_donor_save_audit_before("sdmc:/../wrong", donor, 14, detail, sizeof detail));
    // The added user sorts before the existing one, as in the console report.
    roster_count = 2; before(15); roster_count = 3; roster[2].uid.uid[1] = 1;
    assert(after(15) == IZ_DONOR_AUDIT_EMPTY_ACCOUNT);
    roster_count = 2; before(16); roster_count = 3; put("donor-0/z", "changed");
    assert(after(16) == IZ_DONOR_AUDIT_CHANGED);
    roster_count = 2; before(17); roster_count = 3; put("donor-2/zero", "");
    assert(after(17) == IZ_DONOR_AUDIT_CHANGED);
    assert(!unlink("donor-2/zero"));
    roster_count = 2; before(18); roster_count = 3; assert(!mkdir("donor-2/empty",0700));
    assert(after(18) == IZ_DONOR_AUDIT_CHANGED);
    assert(!rmdir("donor-2/empty"));
    roster_count = 2; before(19); roster_count = 3; roster[2].save_data_type = 3;
    assert(after(19) == IZ_DONOR_AUDIT_CHANGED);
    roster_count = 2; before(20); roster_count = 3; roster[2].save_data_type = 1;
    roster[2].save_data_id = roster[0].save_data_id;
    assert(after(20) == IZ_DONOR_AUDIT_CHANGED);
    // Truncated captures, invalid rows, overflow and trailing data must never
    // pass even if the damaged files are identical and retain an END line.
    static const char *bad[] = {
        "SAVES\t0\nEND\t0\t0\nextra\n", "SAVES\t0\nEND\t1\t0\n",
        "SAVES\t1\nEND\t0\t0\n", "SAVES\t129\nEND\t0\t0\n",
        "SAVES\t18446744073709551616\nEND\t0\t0\n", "SAVES\t0\nEND\t0\t0",
        "SAVES\t1\nSAVE\tinvalid\nENDSAVE\nEND\t0\t0\n"
    };
    for (size_t i=0; i<sizeof bad/sizeof *bad; i++) {
        const uint64_t attempt=100+i;
        char data[512];
        snprintf(data,sizeof data,"BRERUN-DONOR-SAVE-AUDIT\t1\nDONOR\t%016llx\nATTEMPT\t%016llx\n"
                 "SCOPE\tUSER-SPACE-LOGICAL-FILES\n%s",(unsigned long long)donor,(unsigned long long)attempt,bad[i]);
        evidence(path,sizeof path,attempt,"before"); put(path,data);
        evidence(path,sizeof path,attempt,"after"); put(path,data);
        assert(after(attempt)==IZ_DONOR_AUDIT_ERROR);
    }
    roster_count=2; before(21);
    evidence(path,sizeof path,21,"after"); put(path,"truncated");
    assert(after(21)==IZ_DONOR_AUDIT_ERROR);
    puts("Empty account addition, simultaneous edits, empty files, directory changes and corrupted audits passed");
    damage_record = 1;
    assert(!iz_donor_save_audit_before("sdmc:/slot", donor, 200, detail, sizeof detail));
    assert(strstr(detail,"header"));
    damage_record = 0;
    before(201);
    fail_flush = 1;
    assert(after(201)==IZ_DONOR_AUDIT_ERROR);
    fail_flush = 0;
    put("donor-0/z","new data");
    assert(after(201)==IZ_DONOR_AUDIT_CHANGED);
    assert(readonly_opens > 10);
    puts("donor audit: read-only account/device snapshots, canonical order, content/identity changes, immutable evidence and read/flush failures passed");
    return 0;
}
