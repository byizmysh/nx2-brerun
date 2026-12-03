#include "layered/native_resources.h"
#include "layered/upstream/lfs_run.h"
#include "save_backup.h"
#include "settings.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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
enum { FsOpenMode_Write, FsWriteOption_None };

#define R_FAILED(rc) ((rc) != 0)
#define CONTENTS "sdmc:/kaihen/contents"
#define PATCHES "sdmc:/kaihen/exefs_patches/nx2-flow"
#define SAVES_ROOT "sdmc:/nx2"
#define FLOW_STATE "sdmc:/nx2-flow/.layered"
#define FS_MAX_PATH 0x301
static const u64 donor = UINT64_C(0x0100000000001000);
static FsSaveDataInfo accounts[3];
static unsigned account_count;
static unsigned char buf[128];
static int copy_errors;
static const char *fault;
static LfsGame game;
static const LfsGame *G = &game;
static char why[300];
static void *lfs_progress_context;
static void (*lfs_copied)(void *, const char *);

static bool scenario(const char *name) { return fault && !strcmp(fault, name); }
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

static inline Result fsOpenSaveDataInfoReader(FsSaveDataInfoReader *out, FsSaveDataSpaceId space) {
    assert(space == FsSaveDataSpaceId_User);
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
    fs->pending[0] = '\0';
    return 0;
}

static Result fsFsCommit(FsFileSystem *fs) {
    assert(fs->writable);
    if (scenario("commit-error") && fs->allocation == 200) return 1;
    char path[48];
    filesystem_path(path, fs->allocation);
    return !write_bytes(path, fs->pending);
}

static void copy_dir(FsFileSystem *fs, const char *at, const char *to, int depth) {
    assert(!strcmp(at, "/") && !depth);
    char path[300];
    snprintf(path, sizeof path, "%s/progress", to);
    if (fs->writable && fs->allocation == 200 && scenario("card-full")) {
        errno = ENOSPC;
        ++copy_errors;
    } else if ((mkdir(to, 0777) && errno != EEXIST) || !write_bytes(path, fs->pending)) ++copy_errors;
}

static Result fsFsCreateDirectory(FsFileSystem *fs, const char *path) {
    assert(fs->writable && path[0] == '/');
    return 0;
}

static Result fsFsCreateFile(FsFileSystem *fs, const char *path, s64 size, unsigned flags) {
    assert(fs->writable && path[0] == '/' && size >= 0 && (size_t)size < sizeof fs->pending && !flags);
    memset(fs->pending, 0, sizeof fs->pending);
    return 0;
}

static Result fsFsOpenFile(FsFileSystem *fs, const char *path, unsigned mode, FsFile *file) {
    assert(fs->writable && path[0] == '/' && mode == FsOpenMode_Write);
    *file = fs;
    return 0;
}

static Result fsFileWrite(FsFile *file, s64 offset, const void *bytes, size_t count, unsigned flags) {
    assert(offset >= 0 && (size_t)offset + count < sizeof (*file)->pending && flags == FsWriteOption_None);
    memcpy((*file)->pending + offset, bytes, count);
    return 0;
}

static void fsFileClose(FsFile *file) { *file = NULL; }

#define switch_romfs_source(...) false
#define stand_in_out(...) true
#define iz_layered_restore_game_sdk(...) (abort(),false)
#define iz_native_resource_restore(...) (abort(),false)
#define iz_paths_cleanup(...) (abort(),false)
#define iz_prepared_stock_move(...) (abort(),false)
#define flow_check_direct_saves(...) ((void)0)
#include "donor_save_identity.inc"

int main(int argc, char **argv) {
    assert(argc == 4);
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
    if (!strcmp(action, "stage")) {
        game.data = data;
        FlowState s = {.folder=donor, .donor=donor, .content_restored=1};
        strcpy(s.home, "sdmc:/game");
        assert(snprintf(s.slot, sizeof s.slot, "%s/save-lfs-1", data) < (int)sizeof s.slot);
        if (swap_in(donor, s.slot, &s) < 0) {
            fprintf(stderr, "%s\n", why);
            return 1;
        }
        s.saves = 1;
        assert(!state_write(&s));
        return 0;
    }
    assert(!strcmp(action, "recover"));
    FlowState s;
    if (state_read(&s) != 1) return 1;
    const char *step = "";
    const int result = flow_restore_files(&s, &step);
    assert(!result || strstr(step, "donor saves"));
    return result != 0;
}
