// SPDX-License-Identifier: GPL-2.0-or-later
#define _GNU_SOURCE
#include "external_cache.h"
#include "checked_file_io.h"

enum { LOCAL_CAP = 512, CHUNK = 256 * 1024, MAX_FILES = 32 };
typedef struct {
    char name[48];
    uint64_t size;
    uint8_t digest[32];
} File;
typedef struct {
    File entries[MAX_FILES];
    size_t count;
    bool exefs, has_exefs, has_main, has_npdm;
    int error;
} Inventory;
static bool meta_name(const char *s) {
    static const char *const names[] = {"control.nacp", "direct.txt", "info.txt", "icon.jpg", "icon.png"};
    for (size_t i = 0; i < sizeof names / sizeof *names; ++i)
        if (!strcmp(s, names[i])) return true;
    return false;
}
static bool code_name(const char *s) {
    return !strcmp(s, "main") || !strcmp(s, "main.npdm") || !strcmp(s, "rtld") || !strcmp(s, "sdk") ||
           (strlen(s) == 7 && !memcmp(s, "subsdk", 6) && s[6] >= '0' && s[6] <= '9');
}
static int join(char *out, size_t cap, const char *folder, const char *leaf) {
    int n = snprintf(out, cap, "%s%s%s", folder, !strcmp(folder, "/") ? "" : "/", leaf);
    return n < 0 || (size_t)n >= cap ? ENAMETOOLONG : 0;
}
static bool collect(const char *name, bool directory, uint64_t size, void *user) {
    Inventory *inv = user;
    if (!inv->exefs && !strcmp(name, "exefs")) {
        if (!directory || inv->has_exefs) {
            inv->error = EINVAL;
            return false;
        }
        inv->has_exefs = true;
        return true;
    }
    if (!(inv->exefs ? code_name(name) : meta_name(name))) return true;
    if (directory || (inv->exefs && !size) || inv->count >= MAX_FILES) {
        inv->error = EINVAL;
        return false;
    }
    if (size > (inv->exefs ? UINT32_MAX : 16u * 1024 * 1024)) {
        inv->error = EFBIG;
        return false;
    }
    File *f = &inv->entries[inv->count++];
    snprintf(f->name, sizeof f->name, "%s%s", inv->exefs ? "exefs/" : "", name);
    f->size = size;
    if (inv->exefs && !strcmp(name, "main")) inv->has_main = true;
    if (inv->exefs && !strcmp(name, "main.npdm")) inv->has_npdm = true;
    return true;
}
static int compare_file(const void *a, const void *b) {
    return strcmp(((const File *)a)->name, ((const File *)b)->name);
}
static int inventory(const IzExternalSource *source, const char *folder, Inventory *inv) {
    *inv = (Inventory){0};
    char path[IZ_EXT_PATH];
    int rc = join(path, sizeof path, folder, "exefs");
    if (!rc) rc = source->list(source->ctx, folder, collect, inv);
    if (inv->error || rc) return inv->error ? inv->error : rc;
    if (!inv->has_exefs) return ENOENT;
    inv->exefs = true;
    rc = source->list(source->ctx, path, collect, inv);
    if (inv->error || rc) return inv->error ? inv->error : rc;
    if (!inv->has_main || !inv->has_npdm) return ENOENT;
    qsort(inv->entries, inv->count, sizeof(File), compare_file);
    for (size_t i = 1; i < inv->count; ++i)
        if (!strcmp(inv->entries[i - 1].name, inv->entries[i].name)) return EEXIST;
    return 0;
}
static int stream(const IzExternalSource *source, const char *folder, const File *f, void *block, FILE *dest,
                  uint8_t hash[32]) {
    char path[IZ_EXT_PATH];
    int rc = join(path, sizeof path, folder, f->name);
    if (rc) return rc;
    Digest ctx = {0};
    if (!digest_begin(&ctx)) {
        digest_discard(&ctx);
        return ENOMEM;
    }
    for (uint64_t at = 0; !rc && at < f->size;) {
        size_t n = f->size - at < CHUNK ? (size_t)(f->size - at) : CHUNK;
        rc = source->read(source->ctx, path, f->size, at, block, n);
        if (!rc && dest && fwrite(block, 1, n, dest) != n) rc = errno ? errno : EIO;
        if (!rc && !digest_add(&ctx, block, n)) rc = EIO;
        at += n;
    }
    if (rc)
        digest_discard(&ctx);
    else if (!digest_end(&ctx, hash))
        rc = EIO;
    return rc;
}
static int generation(const IzExternalSource *source, const char *folder, Inventory *inv, void *block, char hex[65]) {
    Digest ctx = {0};
    if (!digest_begin(&ctx)) {
        digest_discard(&ctx);
        return ENOMEM;
    }
    int rc = 0;
    for (size_t i = 0; !rc && i < inv->count; ++i) {
        File *f = &inv->entries[i];
        if (source) {
            rc = stream(source, folder, f, block, NULL, f->digest);
        } else {
            // Keep each local file open across sequential blocks during recovery.
            char path[LOCAL_CAP];
            rc = join(path, sizeof path, folder, f->name);
            if (!rc && !hash_file(path, f->size, f->digest)) rc = EIO;
        }
        if (!rc && (!digest_add(&ctx, f->name, strlen(f->name) + 1) || !digest_add(&ctx, f->digest, 32))) rc = EIO;
    }
    if (rc) {
        digest_discard(&ctx);
        return rc;
    }
    uint8_t hash[32];
    if (!digest_end(&ctx, hash)) return EIO;
    for (unsigned i = 0; i < 32; ++i)
        snprintf(hex + i * 2, 3, "%02x", hash[i]);
    return 0;
}
static int local_read(void *ctx, const char *path, uint64_t expected, uint64_t offset, void *out, size_t size) {
    (void)ctx;
    struct stat st;
    if (lstat(path, &st)) return errno;
    if (!S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size != expected || offset > expected ||
        size > expected - offset)
        return EINVAL;
    FILE *f = fopen(path, "rb");
    if (!f) return errno;
    int rc = 0;
    if (fseeko(f, (off_t)offset, SEEK_SET) || fread(out, 1, size, f) != size) rc = EIO;
    if (fclose(f)) rc = EIO;
    return rc;
}
static int check_entries(const char *current, const Inventory *inv, bool exefs) {
    DIR *d = opendir(current);
    if (!d) return errno;
    int rc = 0;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            rc = errno;
            break;
        }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || (!exefs && !strcmp(e->d_name, "exefs"))) continue;
        bool found = false;
        for (size_t i = 0; i < inv->count; ++i) {
            const char *name = inv->entries[i].name;
            if (exefs && !strncmp(name, "exefs/", 6))
                name += 6;
            else if (exefs || strchr(name, '/'))
                continue;
            if (!strcmp(e->d_name, name)) {
                found = true;
                break;
            }
        }
        if (!found) {
            rc = EEXIST;
            break;
        }
    }
    if (closedir(d) && !rc) rc = errno;
    return rc;
}
static int directory(const char *p) {
    struct stat s;
    if (lstat(p, &s)) return errno;
    return S_ISDIR(s.st_mode) ? 0 : ENOTDIR;
}
static int verify(const char *folder, const Inventory *inv, uint64_t title, bool hash_contents,
                  bool (*cancelled)(void *), void *ctx) {
    char path[LOCAL_CAP];
    int rc = directory(folder);
    if (!rc) rc = join(path, sizeof path, folder, "exefs");
    if (!rc) rc = directory(path);
    if (!rc) rc = check_entries(folder, inv, false);
    if (!rc) rc = check_entries(path, inv, true);
    uint64_t npdm_bytes = 0;
    for (size_t i = 0; !rc && i < inv->count; ++i) {
        const File *f = &inv->entries[i];
        if (!strcmp(f->name, "exefs/main.npdm")) npdm_bytes = f->size;
        rc = join(path, sizeof path, folder, f->name);
        struct stat st;
        uint8_t hash[32];
        if (!rc && (lstat(path, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size != f->size ||
                    (hash_contents && (!hash_file_interruptible(path, f->size, hash, cancelled, ctx) || memcmp(hash, f->digest, 32)))))
            rc = cancelled && cancelled(ctx) ? ECANCELED : EIO;
    }
    const IzExternalSource local = {.read = local_read};
    uint64_t actual = 0;
    int kind = 0;
    if (!rc) rc = iz_external_title(&local, folder, npdm_bytes, &actual, &kind, NULL);
    if (!rc && actual != title) rc = EINVAL;
    return rc;
}
static int prepare(const IzExternalSource *source, const char *folder, uint64_t title, const char *root, void *block,
                   char *out, size_t capacity, bool (*cancelled)(void *), void *ctx) {
    Inventory inv;
    int rc = inventory(source, folder, &inv);
    if (rc) return rc;
    char hex[65];
    rc = generation(source, folder, &inv, block, hex);
    if (rc) return rc;
    char parent[LOCAL_CAP], title_name[17], final[LOCAL_CAP], exefs[LOCAL_CAP], stage[LOCAL_CAP];
    snprintf(title_name, sizeof title_name, "%016llX", (unsigned long long)title);
    if ((rc = join(parent, sizeof parent, root, title_name)) || (rc = join(final, sizeof final, parent, hex)) ||
        (rc = join(stage, sizeof stage, parent, ".pending-XXXXXX")))
        return rc;
    if (strlen(final) >= capacity) return ENAMETOOLONG;
    if ((rc = directory(root))) return rc;
    if (mkdir(parent, 0700) && errno != EEXIST) return errno;
    if ((rc = directory(parent))) return rc;
    rc = directory(final);
    if (!rc) {
        rc = verify(final, &inv, title, true, cancelled, ctx);
        if (!rc && (!durable_directory(parent) || !durable_directory(root))) rc = EIO;
        if (!rc) strcpy(out, final);
        return rc;
    }
    if (rc != ENOENT) return rc;
    rc = 0;
    if (!mkdtemp(stage)) return errno;
    bool made_exefs = false;
    size_t created = 0;
    if (!(rc = join(exefs, sizeof exefs, stage, "exefs"))) {
        if (mkdir(exefs, 0700))
            rc = errno;
        else
            made_exefs = true;
    }
    for (size_t i = 0; !rc && i < inv.count; ++i) {
        File *f = &inv.entries[i];
        char path[LOCAL_CAP];
        if ((rc = join(path, sizeof path, stage, f->name))) break;
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd < 0) {
            rc = errno;
            break;
        }
        ++created;
        FILE *file = fdopen(fd, "wb");
        if (!file) {
            rc = errno;
            close(fd);
            break;
        }
        uint8_t digest[32];
        rc = stream(source, folder, f, block, file, digest);
        if (!durable_file(file) && !rc) rc = errno ? errno : EIO;
        if (!rc && memcmp(f->digest, digest, 32)) rc = ESTALE;
    }
    Inventory fresh;
    if (!rc) rc = inventory(source, folder, &fresh);
    if (!rc && inv.count != fresh.count) rc = ESTALE;
    for (size_t i = 0; !rc && i < inv.count; ++i)
        if (inv.entries[i].size != fresh.entries[i].size || strcmp(inv.entries[i].name, fresh.entries[i].name))
            rc = ESTALE;
    if (!rc) rc = verify(stage, &inv, title, true, cancelled, ctx);
    if (!rc && (!durable_directory(exefs) || !durable_directory(stage))) rc = EIO;
    if (!rc && !publish(stage, final, true)) rc = errno ? errno : EIO;
    if (!rc && (!durable_directory(parent) || !durable_directory(root))) rc = EIO;
    if (!rc) {
        strcpy(out, final);
        return 0;
    }
    // Remove only files created during this invocation from its private stage.
    // An interrupted process can leave a hidden stage, never a playable cache.
    for (size_t i = 0; i < created; ++i) {
        char path[LOCAL_CAP];
        if (!join(path, sizeof path, stage, inv.entries[i].name)) unlink(path);
    }
    if (made_exefs) rmdir(exefs);
    rmdir(stage);
    return rc;
}
int iz_external_cache_cancellable(const IzExternalSource *source, const char *folder, uint64_t title, const char *root,
                                  char *out, size_t capacity, bool (*cancelled)(void *), void *ctx) {
    if (!out || !capacity) return EINVAL;
    out[0] = 0;
    if (!source || !source->list || !source->read || !folder || *folder != '/' || !title || !root || !*root)
        return EINVAL;
    void *block = malloc(CHUNK);
    if (!block) return ENOMEM;
    int rc = prepare(source, folder, title, root, block, out, capacity, cancelled, ctx);
    free(block);
    return rc;
}
int iz_external_cache(const IzExternalSource *source, const char *folder, uint64_t title, const char *root,
                      char *out, size_t capacity) {
    return iz_external_cache_cancellable(source, folder, title, root, out, capacity, NULL, NULL);
}
static const char *cache_root(const char *home) {
    static const char *const roots[] = {IZ_EXTERNAL_CACHE_PREFIX, IZ_EXTERNAL_CACHE_PREFIX "-test"};
    for (size_t i = 0; i < sizeof roots / sizeof *roots; ++i) {
        size_t n = strlen(roots[i]);
        if (!strncmp(home, roots[i], n) && home[n] == '/') return roots[i];
    }
    return NULL;
}
bool iz_external_cache_path(const char *home, uint64_t title) {
    if (!home || !title) return false;
    const char *root = cache_root(home);
    if (!root) return false;
    const char *id = home + strlen(root) + 1;
    char name[18];
    snprintf(name, sizeof name, "%016llX/", (unsigned long long)title);
    if (strncmp(id, name, 17)) return false;
    const char *hash = id + 17;
    return strnlen(hash, 65) == 64 && strspn(hash, "0123456789abcdef") == 64;
}
static int local_listing(void *ctx, const char *path, IzExternalVisit visit, void *user) {
    (void)ctx;
    int rc = directory(path);
    if (rc) return rc;
    DIR *d = opendir(path);
    if (!d) return errno;
    unsigned seen = 0;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            rc = errno;
            break;
        }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (++seen > MAX_FILES) {
            rc = E2BIG;
            break;
        }
        char leaf[LOCAL_CAP];
        rc = join(leaf, sizeof leaf, path, e->d_name);
        if (rc) break;
        struct stat st;
        if (lstat(leaf, &st)) {
            rc = errno;
            break;
        }
        if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) {
            rc = EINVAL;
            break;
        }
        if (!visit(e->d_name, S_ISDIR(st.st_mode), (uint64_t)st.st_size, user)) {
            rc = ECANCELED;
            break;
        }
    }
    if (closedir(d) && !rc) rc = errno;
    return rc;
}
static int cache_directories(const char *home, uint64_t title) {
    if (!iz_external_cache_path(home, title)) return EINVAL;
    const char *root = cache_root(home);
    char parent[LOCAL_CAP];
    size_t n = strlen(root) + 17;
    memcpy(parent, home, n);
    parent[n] = 0;
    int rc = directory(IZ_EXTERNAL_CACHE_PARENT);
    if (!rc) rc = directory(root);
    if (!rc) rc = directory(parent);
    return rc ? rc : directory(home);
}
int iz_external_cache_verify(const char *home, uint64_t title) {
    int rc = cache_directories(home, title);
    IzExternalSource src = {.list = local_listing, .read = local_read};
    Inventory inv;
    if (!rc) rc = inventory(&src, home, &inv);
    if (rc) return rc;
    char hash[65];
    rc = generation(NULL, home, &inv, NULL, hash);
    if (!rc && strcmp(hash, strrchr(home, '/') + 1)) rc = ESTALE;
    // The generation hash covers all supported files. Also reject unexpected
    // files/directories and confirm identity in the local program metadata.
    if (!rc) rc = verify(home, &inv, title, false, NULL, NULL);
    return rc;
}
int iz_external_cache_matches_source(const IzExternalSource *src, const char *remote, const char *home, uint64_t title) {
    if (!src || !src->read || !src->list || !remote) return EINVAL;
    Inventory inv;
    int rc = cache_directories(home, title);
    if (!rc) rc = inventory(src, remote, &inv);
    if (rc) return rc;
    void *block = malloc(CHUNK);
    if (!block) return ENOMEM;
    char hash[65];
    rc = generation(src, remote, &inv, block, hash);
    free(block);
    if (!rc && strcmp(hash, strrchr(home, '/') + 1)) rc = ESTALE;
    return rc;
}
