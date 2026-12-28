#include "layered/native_resources.h"
#include "layered/upstream/lfs_run.h"
#include "save_backup.h"
#include "settings.h"
#include <assert.h>
static void br_stage(const char *label) { assert(label && *label); }
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define OPENSSL_SUPPRESS_DEPRECATED
#include <openssl/sha.h>

typedef uint64_t u64;
typedef int64_t s64;
typedef uint32_t Result;
typedef struct { u64 uid[2]; } AccountUid;
typedef enum { FsSaveDataSpaceId_User = 1 } FsSaveDataSpaceId;
enum { FsSaveDataType_Account = 1, FsSaveDataRank_Primary = 0 };
typedef struct {
    u64 save_data_id, application_id, system_save_data_id;
    AccountUid uid;
    uint8_t save_data_space_id, save_data_type, save_data_rank;
    uint16_t save_data_index;
} FsSaveDataInfo;
typedef struct {
    u64 application_id, system_save_data_id;
    AccountUid uid;
    uint8_t save_data_type, save_data_rank;
    uint16_t save_data_index;
} FsSaveDataAttribute;
typedef struct {
    bool filter_by_application_id, filter_by_save_data_type, filter_by_user_id, filter_by_index;
    uint8_t save_data_rank;
    FsSaveDataAttribute attr;
} FsSaveDataFilter;
typedef struct { unsigned cursor; bool filtered; FsSaveDataAttribute expected; } FsSaveDataInfoReader;
typedef struct { u64 allocation; bool writable; char pending[128]; } FsFileSystem;
typedef FsFileSystem *FsFile;
typedef struct { FsFileSystem *save; bool done, empty; } FsDir;
typedef struct { char name[32]; unsigned type; } FsDirectoryEntry;
enum { FsDirEntryType_Dir, FsDirEntryType_File };
enum { FsOpenMode_Read, FsOpenMode_Write };
enum { FsDirOpenMode_ReadDirs = 1, FsDirOpenMode_ReadFiles = 2 };
enum { FsReadOption_None, FsWriteOption_None };

typedef SHA256_CTX Sha256Context;
static void sha256ContextCreate(Sha256Context *sha) { assert(SHA256_Init(sha)); }
static void sha256ContextUpdate(Sha256Context *sha, const void *data, size_t size) { assert(SHA256_Update(sha, data, size)); }
static void sha256ContextGetHash(Sha256Context *sha, unsigned char *digest) { assert(SHA256_Final(digest, sha)); }

#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)
#define CONTENTS "sdmc:/kaihen/contents"
#define PATCHES IZ_LFS_PATCH_ROOT
#define SAVES_ROOT "sdmc:/nx2"
#define OLD_ROOT "sdmc:/nx2-relink"
#include "layered/recovery_paths.h"
#define BR_LFS_STATE IZ_LFS_JOURNAL
#define FS_MAX_PATH 0x301
static const u64 donor = UINT64_C(0x0100000000001000);
static FsSaveDataInfo accounts[3];
static unsigned account_count;
static unsigned char buf[128];
static int copy_errors;
static const char *fault;
static bool expect_sd_commit, sd_committed, staging_saves, baseline_saves;
static unsigned baseline_commits;
static unsigned committed_started;
static char second_game_save[352];
static LfsGame game;
static const LfsGame *G = &game;
static char why[300];
static void *lfs_progress_context;
static void (*lfs_copied)(void *, const char *);

static bool scenario(const char *name) { return fault && !strcmp(fault, name); }
static bool ends_with(const char *path, const char *suffix) {
    size_t n = strlen(path), tail = strlen(suffix);
    return n >= tail && !strcmp(path + n - tail, suffix);
}
struct dirent *__real_readdir(DIR *dir);
struct dirent *__wrap_readdir(DIR *dir) {
    for (struct dirent *entry; (entry = __real_readdir(dir));)
        if (!scenario("short-card-list") || strcmp(entry->d_name, "進行.dat")) return entry;
    return NULL;
}
static u64 folder_of(u64 id) { return id & ~UINT64_C(0xfff); }
static void say(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
}

static void filesystem_path(char out[48], u64 id) {
    snprintf(out, 48, "native/%llu", (unsigned long long)id);
}

static bool read_bytes(const char *path, char out[128]) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    const size_t n = fread(out, 1, 127, f);
    bool ok = feof(f) && !ferror(f);
    out[n] = '\0';
    return !fclose(f) && ok;
}

static bool write_bytes(const char *path, const char *bytes) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    const bool ok = fputs(bytes, f) >= 0;
    return !fclose(f) && ok;
}

static const char second_backup[] = SAVES_ROOT "/.donor-saves/0100000000001000/current/00000000000000000000000000000002/progress";

FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode) {
    if (scenario("journal-read-error") && !strcmp(path,BR_LFS_STATE ".tmp") && mode[0]=='r') {
        errno=EIO;
        return NULL;
    }
    if (scenario("baseline-card-full") && !strcmp(mode, "wb") &&
        strstr(path, "/.original-v1.pending-") && ends_with(path, "/00000000000000000000000000000002/progress")) {
        errno = ENOSPC;
        return NULL;
    }
    if (scenario("baseline-readback-tamper") && !strcmp(mode, "rb") &&
        strstr(path, "/.original-v1.pending-") && ends_with(path, "/00000000000000000000000000000002/progress")) {
        assert(write_bytes(path, "corrupt--2"));
    }
    if (scenario("card-full") && !strcmp(mode, "wb") && strstr(path, "/00000000000000000000000000000002.new/")) {
        errno = ENOSPC;
        return NULL;
    }
    if (scenario("bad-staged-backup") && !strcmp(mode, "rb") && !strcmp(path, second_backup)) {
        assert(write_bytes(second_backup, "corrupt--2"));
    }
    return __real_fopen(path, mode);
}

int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to) {
    if (scenario("baseline-occupied-target") && ends_with(to, "/original-v1")) {
        assert(!mkdir(to, 0777));
        errno = EEXIST;
        return -1;
    }
    int result = __real_rename(from, to);
    if (!result && scenario("cut-after-publication") &&
        ends_with(from, "/00000000000000000000000000000001.new")) _exit(84);
    if (!result && scenario("cut-after-previous") &&
        ends_with(to, "/00000000000000000000000000000001.prev")) _exit(84);
    return result;
}

int __real_remove(const char *path);
int __wrap_remove(const char *path) {
    if (staging_saves && sd_committed && scenario("previous-retained") && !strcmp(path, BR_LFS_STATE ".previous")) {
        errno = EIO;
        return -1;
    }
    return __real_remove(path);
}

int __real_fsync(int fd);
int __wrap_fsync(int fd) {
    char link[64], path[1024];
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    ssize_t n = readlink(link, path, sizeof path - 1);
    assert(n >= 0);
    path[n] = '\0';
    const bool receipt = ends_with(path, "/00000000000000000000000000000002.captured.tmp");
    const bool returned = ends_with(path, "/00000000000000000000000000000001.returned.tmp");
    const bool fresh = ends_with(path, "/00000000000000000000000000000002.new/progress");
    const bool phase = ends_with(path, "/switch/nx2-brerun/.layered.tmp");
    if (receipt && scenario("cut-before-marker-fsync")) _exit(84);
    if (returned && scenario("cut-before-return-fsync")) _exit(84);
    if ((receipt && scenario("marker-fsync-error")) ||
        (returned && scenario("return-fsync-error")) ||
        (fresh && scenario("file-fsync-error")) ||
        (phase && scenario("phase-fsync-error"))) {
        errno = EIO;
        return -1;
    }
    if (fresh && scenario("corrupt-export")) assert(pwrite(fd, "!", 1, 0) == 1);
    if (phase && scenario("changed-home")) {
        // Syntactically valid but unrelated to this launch. Parsing just the phase
        // and donor/slot cannot tell that the SD write changed a different field.
        char data[1024]={0};
        FILE *file=__real_fopen(path,"r");
        assert(file && fread(data,1,sizeof data-1,file)>0 && !fclose(file));
        const char *entry=strstr(data,"home\tsdmc:/game\n");
        assert(entry && pwrite(fd,"x",1,entry-data+11)==1);
    }
    if (phase && scenario("corrupt-phase")) {
        char data[512] = {0};
        FILE *file = __real_fopen(path, "r");
        assert(file && fread(data, 1, sizeof data - 1, file) > 0 && !fclose(file));
        const char *entry = strstr(data, "saves\t3\n");
        assert(entry && pwrite(fd, "1", 1, entry - data + sizeof("saves\t") - 1) == 1);
    }
    return __real_fsync(fd);
}

static inline Result fsOpenSaveDataInfoReader(FsSaveDataInfoReader *out, FsSaveDataSpaceId space) {
    assert(space == FsSaveDataSpaceId_User);
    if (scenario("baseline-enumeration-error")) return 1;
    *out = (FsSaveDataInfoReader){0};
    return 0;
}

static inline Result fsOpenSaveDataInfoReaderWithFilter(FsSaveDataInfoReader *out, FsSaveDataSpaceId space,
                                                      const FsSaveDataFilter *filter) {
    assert(space == FsSaveDataSpaceId_User && filter->filter_by_application_id && filter->filter_by_save_data_type &&
           filter->filter_by_user_id && filter->filter_by_index && filter->save_data_rank == FsSaveDataRank_Primary);
    if (scenario("metadata-error") && filter->attr.uid.uid[0] == 2) return 1;
    *out = (FsSaveDataInfoReader){.filtered=true, .expected=filter->attr};
    return 0;
}

static bool matching_attributes(const FsSaveDataInfo *i, const FsSaveDataAttribute *a) {
    return a->application_id == i->application_id && a->system_save_data_id == i->system_save_data_id &&
        !memcmp(&a->uid, &i->uid, sizeof(AccountUid)) && a->save_data_type == i->save_data_type &&
        a->save_data_rank == i->save_data_rank && a->save_data_index == i->save_data_index;
}

static inline Result fsSaveDataInfoReaderRead(FsSaveDataInfoReader *reader, FsSaveDataInfo *out, s64 room, s64 *count) {
    *count = 0;
    while (reader->cursor < account_count && *count < room) {
        const FsSaveDataInfo *row = &accounts[reader->cursor++];
        if (!reader->filtered || matching_attributes(row, &reader->expected)) out[(*count)++] = *row;
    }
    return 0;
}

static inline void fsSaveDataInfoReaderClose(FsSaveDataInfoReader *reader) { (void)reader; }

static Result mount_save(FsFileSystem *fs, FsSaveDataSpaceId space, const FsSaveDataAttribute *a, bool writable) {
    assert(space == FsSaveDataSpaceId_User);
    for (unsigned k = 0; k < account_count; ++k) {
        FsSaveDataInfo *current = accounts + k;
        if (!matching_attributes(current, a)) continue;
        if ((!writable && scenario("change-on-read-open")) || (writable && scenario("change-on-write-open"))) {
            if (current->save_data_id == 100) current->save_data_id = 101;
        }
        *fs = (FsFileSystem){.allocation=current->save_data_id, .writable=writable};
        char path[48];
        filesystem_path(path, fs->allocation);
        if (staging_saves && writable && fs->allocation == 200 && scenario("donor-changed-before-staging"))
            assert(write_bytes(path, "new donor progress"));
        return !read_bytes(path, fs->pending);
    }
    return 1;
}

static inline Result fsOpenSaveDataFileSystem(FsFileSystem *fs, FsSaveDataSpaceId space, const FsSaveDataAttribute *a) {
    return mount_save(fs, space, a, true);
}

static inline Result fsOpenReadOnlySaveDataFileSystem(FsFileSystem *fs, FsSaveDataSpaceId space, const FsSaveDataAttribute *a) {
    return mount_save(fs, space, a, false);
}

static inline void fsFsClose(FsFileSystem *fs) { memset(fs, 0, sizeof *fs); }

static Result fsFsCleanDirectoryRecursively(FsFileSystem *fs, const char *path) {
    assert(fs->writable && !strcmp(path, "/"));
    if (fs->allocation == 200 && scenario("restore-clean-failure")) return 0x1001;
    assert(!expect_sd_commit || sd_committed);
    assert(!staging_saves || (sd_committed && committed_started == fs->allocation / 100));
    assert(fs->allocation != 100 || !scenario("never-write-first"));
    assert(fs->allocation != 200 || !scenario("never-write-second"));
    fs->pending[0] = '\0';
    return 0;
}

static Result fsFsCommit(FsFileSystem *fs) {
    assert(fs->writable);
    if (scenario("commit-error") && fs->allocation == 200) return 1;
    char path[48];
    filesystem_path(path, fs->allocation);
    const bool written = write_bytes(path, fs->pending);
    if (written && fs->allocation == 100 && scenario("cut-after-native-commit")) _exit(84);
    return !written;
}

static Result fsdevCommitDevice(const char *device) {
    if (baseline_saves) {
        assert(!strcmp(device, "sdmc"));
        ++baseline_commits;
        if (scenario("baseline-commit-error") ||
            (scenario("baseline-final-commit-error") && baseline_commits == 2)) return 1;
        if (scenario("baseline-cut-after-first-commit") && baseline_commits == 1) _exit(84);
        return 0;
    }
    assert((expect_sd_commit || staging_saves) && !strcmp(device, "sdmc"));
    FILE *journal = fopen(BR_LFS_STATE, "r");
    assert(journal);
    unsigned phase = 0, started = 0;
    for (char line[512]; fgets(line, sizeof line, journal);) {
        if (sscanf(line, "saves\t%u", &phase) == 1) continue;
        sscanf(line, "save_started\t%u", &started);
    }
    assert(!fclose(journal));
    if (staging_saves) {
        assert((phase == 2 && started >= committed_started) || (phase == 1 && started == account_count));
        if (started == 1 && scenario("prepare-sd-commit-error")) return 1;
        if (started == 1 && scenario("cut-before-prepare-commit")) _exit(84);
    } else assert(phase == 3 || (phase == 2 && started));
    if (scenario("sd-commit-error")) return 1;
    if (scenario("cut-before-sd-commit")) _exit(84);
    if (sd_committed && scenario("return-sd-commit-error")) return 1;
    committed_started = started;
    sd_committed = true;
    if (staging_saves && started == 1 && scenario("cut-after-prepare-commit")) _exit(84);
    return 0;
}

static Result fsFsOpenDirectory(FsFileSystem *fs, const char *path, unsigned mode, FsDir *dir) {
    assert(mode == (FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles));
    assert(!strcmp(path, "/") || !strcmp(path, "/empty"));
    *dir = (FsDir){.save=fs, .empty=!strcmp(path, "/empty") || !fs->pending[0]};
    return 0;
}

static bool unicode_original(const FsFileSystem *fs) {
    return fs->allocation == 200 && !strcmp(fs->pending, "original-2") && scenario("unicode-original");
}

static Result fsDirRead(FsDir *dir, s64 *count, s64 capacity, FsDirectoryEntry *entries) {
    assert(capacity >= 2);
    *count = 0;
    if (dir->done || dir->empty || (dir->save->allocation == 200 && scenario("short-native-list"))) return 0;
    dir->done = true;
    if (unicode_original(dir->save)) {
        entries[(*count)++] = (FsDirectoryEntry){.name="進行.dat", .type=FsDirEntryType_File};
        entries[(*count)++] = (FsDirectoryEntry){.name="empty", .type=FsDirEntryType_Dir};
    } else entries[(*count)++] = (FsDirectoryEntry){.name="progress", .type=FsDirEntryType_File};
    return 0;
}

static Result fsDirGetEntryCount(FsDir *dir, s64 *count) {
    *count = dir->empty ? 0 : unicode_original(dir->save) ? 2 : 1;
    return 0;
}

static void fsDirClose(FsDir *dir) { dir->done = true; }

static Result fsFsCreateDirectory(FsFileSystem *fs, const char *path) {
    assert(fs->writable && path[0] == '/');
    return 0;
}

static Result fsFsCreateFile(FsFileSystem *fs, const char *path, s64 size, unsigned flags) {
    assert(fs->writable && path[0] == '/' && size >= 0 && (size_t)size < sizeof fs->pending && !flags);
    if (fs->allocation == 200 && scenario("restore-create-failure")) return 0x1002;
    if (scenario("backup-changed-during-copy") && fs->allocation == 200 && !strcmp(path, "/progress"))
        assert(write_bytes(second_backup, "corrupt--2"));
    if (staging_saves && fs->allocation == 200 && scenario("slot-changed-during-copy"))
        assert(write_bytes(second_game_save, "newer-play-2!"));
    memset(fs->pending, 0, sizeof fs->pending);
    return 0;
}

static Result fsFsOpenFile(FsFileSystem *fs, const char *path, unsigned mode, FsFile *file) {
    assert(path[0] == '/' && (mode == FsOpenMode_Read || (fs->writable && mode == FsOpenMode_Write)));
    if (mode == FsOpenMode_Write && fs->allocation == 200 && scenario("restore-open-failure")) return 0x1003;
    *file = fs;
    return 0;
}

static Result fsFileGetSize(FsFile *file, s64 *size) {
    *size = (s64)strlen((*file)->pending);
    return 0;
}

static Result fsFileRead(FsFile *file, s64 offset, void *bytes, u64 size, unsigned flags, u64 *read) {
    assert(offset >= 0 && (u64)offset + size <= strlen((*file)->pending) && flags == FsReadOption_None);
    if ((*file)->allocation == 200 &&
        (scenario("native-read-error") || ((*file)->writable && scenario("live-read-error")))) return 1;
    memcpy(bytes, (*file)->pending + offset, (size_t)size);
    *read = size;
    return 0;
}

static Result fsFileWrite(FsFile *file, s64 offset, const void *bytes, size_t count, unsigned flags) {
    assert(offset >= 0 && (size_t)offset + count < sizeof (*file)->pending && flags == FsWriteOption_None);
    if ((*file)->allocation == 200 && scenario("restore-write-failure")) return 0x1004;
    memcpy((*file)->pending + offset, bytes, count);
    return 0;
}

static void fsFileClose(FsFile *file) { *file = NULL; }

#include "external_cache.h"
#define iz_external_cache_path(...) (abort(), false)
#define iz_external_cache_verify(...) (abort(), EIO)
#define switch_romfs_source(...) false
#define stand_in_out(...) true
#define iz_layered_restore_game_sdk(...) (abort(),false)
#define iz_native_resource_restore(...) (abort(),false)
#define iz_paths_cleanup(...) (abort(),false)
#define iz_prepared_stock_move(...) (abort(),false)
#define br_lfs_check_direct_saves(...) ((void)0)
typedef struct { s64 journal_size; } FsSaveDataExtraData;
static Result fsReadSaveDataFileSystemExtraDataBySaveDataSpaceId(FsSaveDataExtraData *out, size_t size,
                                                                 FsSaveDataSpaceId space, u64 id) {
    (void)out; (void)size; (void)space; (void)id;
    return 1;
}
#define fsFsDeleteDirectory(...) (abort(), 1)
#define fsFsRenameFile(...) (abort(), 1)
#define fsFsRenameDirectory(...) (abort(), 1)
#include "donor_save_identity.inc"

int main(int argc, char **argv) {
    assert(argc == 4);
    char base[224], user_path[256];
    FsSaveDataInfo check_user={0};
    memset(base,'x',sizeof base);
    base[223]=0;
    assert(!user_dir(user_path,sizeof user_path,base,&check_user));
    base[222]=0;
    assert(user_dir(user_path,sizeof user_path,base,&check_user));
    assert(strlen(user_path)==255 && user_path[222]=='/');
    const char *action = argv[1];
    const char *data = argv[2];
    fault = argv[3];
    if (!strcmp(action, "lookup")) {
        char path[256];
        assert(iz_title_data_path(NULL, UINT64_C(0x0100000000101000), "nsz-", "-layeredfs", true, path, sizeof path));
        puts(path);
        return 0;
    }
    account_count = scenario("new-account") ? 3 : 2;
    for (unsigned k = 0; k < account_count; ++k) {
        accounts[k] = (FsSaveDataInfo){.application_id=donor, .uid={{k+1, 0}}, .save_data_id=100*(k+1),
            .save_data_space_id=FsSaveDataSpaceId_User, .save_data_type=FsSaveDataType_Account};
    }
    if (scenario("recreated")) accounts[1].save_data_id = 201;
    if (scenario("missing")) account_count = 1;
    if (scenario("changed-index")) accounts[1].save_data_index = 1;
    if (scenario("changed-program")) accounts[1].application_id++;
    if (scenario("reordered")) {
        FsSaveDataInfo first = accounts[0];
        accounts[0] = accounts[1];
        accounts[1] = first;
    }
    if (!strcmp(action, "baseline")) {
        baseline_saves = true;
        return !back_up_saves(donor);
    }
    if (!strcmp(action, "stage")) {
        game.data = data;
        BrLaunchState s = {.folder=donor, .donor=donor, .content_restored=1};
        strcpy(s.home, "sdmc:/game");
        assert(snprintf(s.slot, sizeof s.slot, "%s/saves/slot-1", data) < (int)sizeof s.slot);
        assert(snprintf(second_game_save, sizeof second_game_save, "%s/00000000000000000000000000000002/progress", s.slot) <
               (int)sizeof second_game_save);
        staging_saves = true;
        if (swap_in(donor, s.slot, &s) < 0) {
            fprintf(stderr, "%s\n", why);
            return 1;
        }
        s.saves = 1;
        assert(commit_swap_phase(&s));
        return 0;
    }
    if (!strcmp(action, "probe")) {
        BrLaunchState current;
        return state_read(&current)!=1;
    }
    assert(!strcmp(action, "recover"));
    BrLaunchState s;
    if (state_read(&s) != 1) return 1;
    expect_sd_commit = (s.save_roster >= SAVE_ROSTER_VERIFIED_EXPORTS && (s.saves == 1 || s.saves == BR_LFS_SAVE_EXPORTS_READY)) ||
                       (s.save_roster >= SAVE_ROSTER_VERIFIED_PREPARATION && s.saves == 2 && s.save_started);
    const char *step = "";
    const int result = br_lfs_restore_files(&s, &step);
    assert(!result || strstr(step, "donor saves") || strstr(step, "A system save changed"));
    return result != 0 || br_lfs_clear_state() != 0;
}
