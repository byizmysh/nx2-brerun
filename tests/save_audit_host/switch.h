// Host mock declarations for the read-only donor audit. No write-capable save
// or file API is declared or implemented, so accidental calls fail the build.
#ifndef SAVE_AUDIT_HOST_SWITCH_H
#define SAVE_AUDIT_HOST_SWITCH_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <openssl/sha.h>
typedef uint64_t u64;
typedef int64_t s64;
typedef uint32_t Result;
#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)
typedef struct { uint64_t uid[2]; } AccountUid;
typedef enum { FsSaveDataSpaceId_User = 1 } FsSaveDataSpaceId;
enum { FsSaveDataType_Account = 1, FsSaveDataType_Device = 3, FsSaveDataRank_Primary = 0 };
enum { FsDirEntryType_Dir, FsDirEntryType_File };
enum { FsOpenMode_Read = 1, FsDirOpenMode_ReadDirs = 1, FsDirOpenMode_ReadFiles = 2, FsReadOption_None = 0 };
typedef struct {
    uint64_t save_data_id;
    uint8_t save_data_space_id, save_data_type;
    AccountUid uid;
    uint64_t system_save_data_id, application_id;
    uint16_t save_data_index;
    uint8_t save_data_rank;
} FsSaveDataInfo;
typedef struct {
    uint64_t application_id;
    AccountUid uid;
    uint64_t system_save_data_id;
    uint8_t save_data_type, save_data_rank;
    uint16_t save_data_index;
} FsSaveDataAttribute;
typedef struct { size_t cursor; } FsSaveDataInfoReader;
typedef struct { unsigned index; } FsFileSystem;
typedef struct { FILE *file; } FsFile;
typedef struct { char name[0x301]; int8_t type; int64_t file_size; } FsDirectoryEntry;
typedef struct { FsDirectoryEntry *entries; size_t cursor, count; } FsDir;
typedef SHA256_CTX Sha256Context;
static inline void sha256ContextCreate(Sha256Context *ctx) { SHA256_Init(ctx); }
static inline void sha256ContextUpdate(Sha256Context *ctx, const void *p, size_t n) { SHA256_Update(ctx, p, n); }
static inline void sha256ContextGetHash(Sha256Context *ctx, void *p) { SHA256_Final((unsigned char *)p, ctx); }
Result fsOpenSaveDataInfoReader(FsSaveDataInfoReader *, FsSaveDataSpaceId);
Result fsSaveDataInfoReaderRead(FsSaveDataInfoReader *, FsSaveDataInfo *, size_t, s64 *);
void fsSaveDataInfoReaderClose(FsSaveDataInfoReader *);
Result fsOpenReadOnlySaveDataFileSystem(FsFileSystem *, FsSaveDataSpaceId, const FsSaveDataAttribute *);
Result fsFsOpenFile(FsFileSystem *, const char *, unsigned, FsFile *);
Result fsFileGetSize(FsFile *, s64 *);
Result fsFileRead(FsFile *, s64, void *, u64, unsigned, u64 *);
void fsFileClose(FsFile *);
Result fsFsOpenDirectory(FsFileSystem *, const char *, unsigned, FsDir *);
Result fsDirRead(FsDir *, s64 *, size_t, FsDirectoryEntry *);
Result fsDirGetEntryCount(FsDir *, s64 *);
void fsDirClose(FsDir *);
void fsFsClose(FsFileSystem *);
#endif
