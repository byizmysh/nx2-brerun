#ifndef IZ_STORAGE_H
#define IZ_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

typedef enum {
    IZ_STORAGE_SOURCE, IZ_STORAGE_UPDATES, IZ_STORAGE_DLC, IZ_STORAGE_IMPORT, IZ_STORAGE_PREPARED, IZ_STORAGE_MODS,
    IZ_STORAGE_LIVE, IZ_STORAGE_BACKUPS, IZ_STORAGE_EXPORTS, IZ_STORAGE_CACHE, IZ_STORAGE_GROUPS
} IzStorageGroup;
typedef struct { uint64_t bytes, files; bool incomplete; } IzStorageUsage;
typedef struct {
    IzStorageUsage groups[IZ_STORAGE_GROUPS];
    uint64_t available;
    bool free_known;
} IzStorageReport;

void iz_storage_measure(const char *self, uint64_t title, bool switch1, const char *source,
                        const char *imported, IzStorageReport *report, bool (*stop)(void *), void *context);
void iz_storage_inspect(const char *self, uint64_t title, bool switch1, const char *source,
                        const char *imported, IzStorageReport *report);
enum { BR_FILE_LIMIT=96, BR_FILE_PAGE=7 };
enum { BR_SOURCE_IMAGE, BR_SOURCE_UPDATE, BR_SOURCE_DLC, BR_SOURCE_TRANSFER, BR_SOURCE_PENDING };
typedef struct {
    char path[512];
    uint64_t bytes;
    uint32_t version;
    unsigned kind;
    time_t modified;
    bool incomplete,possible_copy,shared,same_name,split;
} BrStorageItem;
typedef struct {
    BrStorageItem rows[BR_FILE_LIMIT];
    unsigned count, cursor, archive_count;
    bool incomplete, index_incomplete;
    unsigned order[BR_FILE_LIMIT], sort, first_pick, second_pick;
    enum { BR_PAIR_NONE, BR_PAIR_BUSY, BR_PAIR_MATCH, BR_PAIR_OTHER } pair;
} BrFileReview;
enum { BR_FILES_INDEX, BR_FILES_SIZE, BR_FILES_DATE, BR_FILES_NAME, BR_FILES_SORTS };
void br_files_sort(BrFileReview *list,unsigned sort);
void br_files_compare(BrFileReview *list,bool (*stop)(void *),void *context);
void br_files_usage(const BrFileReview *list,IzStorageReport *storage,const char *source,
                    bool (*stop)(void *),void *context);
static inline unsigned br_review_index(const BrFileReview *list,unsigned row) {
    return list->sort ? list->order[row] : row;
}
void iz_storage_inspect_inbox(BrFileReview *list,bool (*stop)(void *),void *context);
#endif
