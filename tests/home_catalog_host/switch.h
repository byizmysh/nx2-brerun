#pragma once
#include <stddef.h>
#include <stdint.h>
typedef int32_t s32;
typedef uint64_t u64;
typedef int Result;
#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)
enum { NsApplicationControlSource_Storage = 2, NcmContentMetaType_Application = 128,
       NcmContentMetaType_Patch, NcmStorageId_GameCard = 2, NcmStorageId_BuiltInUser = 4,
       NcmStorageId_SdCard };
typedef struct { char name[256]; } NacpLanguageEntry;
typedef struct { NacpLanguageEntry name; } NacpStruct;
typedef struct { NacpStruct nacp; } NsApplicationControlData;
typedef struct { uint64_t application_id; } NsApplicationRecord;
typedef struct { unsigned char meta_type, storageID; uint32_t version; uint64_t application_id; } NsApplicationContentMetaStatus;
Result nsInitialize(void);
void nsExit(void);
Result nsListApplicationRecord(NsApplicationRecord *out,s32 size,s32 offset,s32 *count);
Result nsGetApplicationControlData(int source,uint64_t id,NsApplicationControlData *out,size_t room,u64 *size);
Result nacpGetLanguageEntry(NacpStruct *control,NacpLanguageEntry **entry);
Result nsListApplicationContentMetaStatus(uint64_t id,s32 offset,NsApplicationContentMetaStatus *out,s32 size,s32 *count);
