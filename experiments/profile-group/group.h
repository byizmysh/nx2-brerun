#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct PgView PgView;
typedef struct {
    const char *path;
    uint64_t size;
    void *context;
    bool (*read)(void *context, uint64_t offset, void *target, size_t count);
} PgFile;
typedef enum { PG_OK, PG_IO, PG_INVALID, PG_CONFLICT, PG_SPACE, PG_UNCERTAIN } PgResult;

// root is an existing directory owned by this application. A view pins one logical generation.
PgResult pg_open(const char *root, PgView **view);
void pg_close(PgView *view);
uint64_t pg_generation(const PgView *view);
bool pg_recovered_previous(const PgView *view);
size_t pg_count(const PgView *view);
const char *pg_path(const PgView *view, size_t index);
bool pg_file_size(const PgView *view, const char *path, uint64_t *size);
bool pg_read(const PgView *view, const char *path, void *output, size_t capacity);
// Publish a COMPLETE replacement file group. Omitted names disappear in the new generation.
// Supply stable input bytes until return. PG_UNCERTAIN requires reopening before retrying.
PgResult pg_commit(const PgView *base, const PgFile *files, size_t count);
// Offline maintenance, only after all users of this private store have closed their views/writers.
PgResult pg_compact_offline(const char *root);
const char *pg_result(PgResult result);
#ifdef __cplusplus
}
#endif
