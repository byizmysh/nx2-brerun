// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../install_layout.h"
#include "file_return.h"
#include "recovery_paths.h"
#include "bridge.h"
#include "launch_observation.h"
#include "../library_cache.h"
#include "../save_backup.h"
#include "../sd_rename.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef __SWITCH__
#include <openssl/evp.h>
#endif

#define CONTENT "sdmc:/kaihen/contents"
#define GAMES IZ_SHARED_DATA "/games"
#define NATIVE IZ_SHARED_DATA "/native-switch"
#define RECORD IZ_LFS_FILE_RETURN
#define NATIVE_NPDM_BACKUP ".brerun-memory.original"
#define FLOW_NPDM_BACKUP "main.npdm.game.nx2"
#define FLOW_NPDM_MARKER "main.npdm.nx2"
static const char *const parts[] = {"exefs", "exefs.nsp", "romfs.bin", "romfs", "romfs.whole", "romfs.layer.bin"};
enum { PARTS = sizeof parts / sizeof *parts };
typedef struct {
    char magic[8], home[256], image[512];
    uint64_t donor;
    uint32_t mask, kept, overlay, serial;
    uint64_t nonce;
} ReturnRecord;
enum { RETURN_DIGEST_BYTES = 32 };
typedef struct {
    ReturnRecord record;
    uint64_t part;
    unsigned char digest[RETURN_DIGEST_BYTES];
} ReturnPart;

static bool join(char *out, size_t size, const char *parent, const char *name) {
    return snprintf(out, size, "%s/%s", parent, name) < (int)size;
}
static void source_dir(char at[96], uint64_t donor) {
    snprintf(at, 96, CONTENT "/%016" PRIx64, donor);
}
// 0 absent, 1 directory, 2 regular file, -1 unexpected type or IO error.
static int kind(const char *path) {
    struct stat s;
    if (lstat(path, &s)) return errno == ENOENT ? 0 : -1;
    return S_ISDIR(s.st_mode) ? 1 : S_ISREG(s.st_mode) ? 2 : -1;
}
// kaiHEN may still list held-open content for which stat reports ENOENT.
// Before claiming or moving a path, require its parent listing to agree.
static int checked_kind(const char *path) {
    int k = kind(path);
    if (k) return k;
    char parent[512];
    if (strlen(path) >= sizeof parent) return -1;
    strcpy(parent, path);
    char *slash = strrchr(parent, '/');
    if (!slash) return -1;
    *slash = 0;
    DIR *dir = opendir(parent);
    if (!dir) return errno == ENOENT ? 0 : -1;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) k = -1;
            break;
        }
        if (!strcasecmp(entry->d_name, slash + 1)) {
            k = -1;
            break;
        }
    }
    return closedir(dir) ? -1 : k;
}
static int checked_child(const char *dir, const char *leaf) {
    char path[512];
    return join(path, sizeof path, dir, leaf) ? checked_kind(path) : -1;
}
static int child(const char *dir, const char *leaf) {
    char path[512];
    return join(path, sizeof path, dir, leaf) ? kind(path) : -1;
}
static int members(const char *dir) {
    unsigned mask = 0;
    for (unsigned i = 0; i < PARTS; ++i) {
        const int k = child(dir, parts[i]);
        if (k < 0) return -1;
        if (k) mask |= 1U << i;
    }
    return (int)mask;
}
int iz_return_detect(uint64_t donor) {
    char at[96];
    source_dir(at, donor);
    const int folder = checked_kind(at);
    if (!folder) return 0;
    if (folder != 1) return -1;
    const int main = checked_child(at, "exefs/main"), package = checked_child(at, "exefs.nsp");
    if (main < 0 || package < 0) return -1;
    if (main != 2 && package != 2) return 0; // A standalone image or its sidecars can be the donor's mod.
    const char *const marks[] = {"nx2.ini", "romfs.bin", "romfs.whole", "romfs.layer.bin", "exefs/sdk.nx2", "romfs"};
    for (size_t i = 0; i < sizeof marks / sizeof *marks; ++i) {
        const int k = checked_child(at, marks[i]);
        if (k) return k > 0 ? 1 : -1;
    }
    return 0;
}
uint64_t iz_return_find(void) {
    DIR *dir = opendir(CONTENT);
    if (!dir) return 0;
    uint64_t donor = 0;
    struct dirent *e;
    while ((e = readdir(dir))) {
        if (strlen(e->d_name) != 16 || strspn(e->d_name, "0123456789abcdefABCDEF") != 16) continue;
        uint64_t id = strtoull(e->d_name, NULL, 16);
        // Only volunteer an unrecorded session on startup when there is a separate
        // donor backup or path manifest. Other candidates are offered if selected for launch.
        char at[96], held[104];
        source_dir(at, id);
        snprintf(held, sizeof held, "%s.kept", at);
        if ((kind(held) == 1 || child(at, "nx2.ini") == 2) && iz_return_detect(id) == 1) {
            donor = id;
            break;
        }
    }
    closedir(dir);
    return donor;
}
static bool component(const char *s) {
    if (!*s || *s == '.' || s[strlen(s) - 1] == '.' || s[strlen(s) - 1] == ' ' || strpbrk(s, "/\\:*?\"<>|") ||
        strcspn(s, "\t\r\n") != strlen(s))
        return false;
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p)
        if (*p < 32) return false;
    static const char *const excluded[] = {"data",      "saves",   "save",         "exefs",         "romfs",
                                           "romfs.bin", "mods", "downloads",         "exefs_patches", "cache",
                                           "control",   "backups", "save-backups", "sdmc"};
    for (size_t i = 0; i < sizeof excluded / sizeof *excluded; ++i)
        if (!strcasecmp(s, excluded[i])) return false;
    return strncasecmp(s, "save-", 5) && strncasecmp(s, "nsz-", 4) && !iz_library_switch1_import_dir(s);
}
static bool under(const char *p, const char *root) {
    size_t n = strlen(root);
    return !strncasecmp(p, root, n) && p[n] == '/' && p[n + 1];
}
static bool library_path(const char *home, bool missing_ok, bool import_leaf) {
    const char *base = NULL;
    if (!home || strlen(home) >= 256 || strncmp(home, "sdmc:/", 6)) return false;
    char root[160];
    if (under(home, NATIVE)) base = NATIVE;
    for (size_t i = 0; !base && iz_library_roots[i]; ++i) {
        if (join(root, sizeof root, "sdmc:", iz_library_roots[i]) && under(home, root)) base = root;
    }
    if (!base) return false;
    char path[256];
    strcpy(path, "sdmc:");
    const char *p = home + 6;
    size_t base_len = strlen(base);
    while (*p) {
        size_t n = strcspn(p, "/");
        if (!n || (p[n] && !p[n + 1])) return false;
        size_t used = strlen(path);
        path[used] = '/';
        memcpy(path + used + 1, p, n);
        path[used + 1 + n] = 0;
        if (strlen(path) > base_len) {
            char *leaf = path + used + 1;
            if (import_leaf && !p[n] && iz_library_switch1_import_dir(leaf)) {
                char *dot = strrchr(leaf, '.');
                *dot = 0;
                bool allowed = component(leaf);
                *dot = '.';
                if (!allowed) return false;
            } else if (!component(leaf))
                return false;
        }
        int k = kind(path);
        if (k != 1 && !(missing_ok && !k && !p[n])) return false;
        p += n;
        if (*p) ++p;
    }
    return true;
}
static bool home_path(const char *home, bool missing_ok) {
    return library_path(home, missing_ok, false);
}
static int empty_dir(const char *path) {
    DIR *d = opendir(path);
    if (!d) return -1;
    int empty = 1;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            if (errno) empty = -1;
            break;
        }
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
            empty = 0;
            break;
        }
    }
    return closedir(d) ? -1 : empty;
}
static bool destination(const char *home, int offered) {
    int existing = members(home);
    if (existing < 0 || (existing & 3) || (existing & offered & ~(1U << 3))) return false;
    return empty_dir(home) == 1 || existing || child(home, "info.txt") == 2 || child(home, "direct.txt") == 2 ||
           child(home, "control.nacp") == 2;
}
static bool isgameid(uint64_t id) {
    return id >> 56 == 1 || id >> 56 == 4;
}
static uint64_t descriptor_title(const char *file) {
    if (kind(file) != 2) return 0;
    FILE *f = fopen(file, "rb");
    if (!f) return 0;
    unsigned char h[0x80], aci[0x18];
    uint32_t offset;
    uint64_t id = 0;
    if (fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "META", 4)) {
        memcpy(&offset, h + 0x70, 4);
        if (offset >= sizeof h && offset <= 0x10000 && !fseek(f, (long)offset, SEEK_SET) &&
            fread(aci, 1, sizeof aci, f) == sizeof aci && !memcmp(aci, "ACI0", 4))
            memcpy(&id, aci + 0x10, 8);
    }
    fclose(f);
    return isgameid(id) ? id : 0;
}
static uint64_t title_from(const char *folder) {
    // A stranded Flow ExeFS can carry its own backup through a later BreRun launch.
    // A Flow marker alone describes a donor copy, so it cannot identify the original game.
    char file[320];
    if (!join(file, sizeof file, folder, "exefs/" FLOW_NPDM_BACKUP)) return 0;
    if (checked_kind(file) != 0) return descriptor_title(file);
    if (checked_child(folder, "exefs/" FLOW_NPDM_MARKER) != 0) return 0;
    if (!join(file, sizeof file, folder, NATIVE_NPDM_BACKUP)) return 0;
    if (checked_kind(file) != 0) return descriptor_title(file);
    return join(file, sizeof file, folder, "exefs/main.npdm") ? descriptor_title(file) : 0;
}
static uint64_t folder_title(const char *home) {
    char p[320], line[256];
    uint64_t id = 0;
    if (join(p, sizeof p, home, "info.txt") && kind(p) == 2) {
        FILE *f = fopen(p, "r");
        if (f) {
            while (fgets(line, sizeof line, f))
                if (sscanf(line, "title_id=%16" SCNx64, &id) == 1) break;
            fclose(f);
        }
    }
    if (!isgameid(id)) {
        const char *leaf = strrchr(home, '/') + 1;
        if (strspn(leaf, "0123456789abcdefABCDEF") == 16 && (!leaf[16] || leaf[16] == '-'))
            id = strtoull(leaf, NULL, 16);
    }
    return isgameid(id) ? id : 0;
}
static void ini_home(const char *at, char out[256]) {
    char p[320], line[600];
    out[0] = 0;
    if (!join(p, sizeof p, at, "nx2.ini") || kind(p) != 2) return;
    FILE *f = fopen(p, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        char *end = eq;
        while (end > line && isspace((unsigned char)end[-1]))
            --end;
        *end = 0;
        if (strcmp(line, "image") && strcmp(line, "dir")) continue;
        char *v = eq + 1;
        while (*v == ' ')
            ++v;
        v[strcspn(v, "\r\n")] = 0;
        char *slash = strrchr(v, '/');
        if (!slash || (strcasecmp(slash, "/romfs.bin") && strcasecmp(slash, "/romfs"))) continue;
        *slash = 0;
        if (snprintf(p, sizeof p, "%s%s", *v == '/' ? "sdmc:" : "", v) < (int)sizeof p && strlen(p) < 256 &&
            (home_path(p, false) || iz_library_switch1_import_dir(p))) {
            strcpy(out, p);
            break;
        }
    }
    fclose(f);
}
typedef struct {
    char path[256];
    int score;
} Choice;
typedef struct {
    char folder[256], stage[256];
} Import;
static Import *imports;
static size_t import_count;
static Choice *choices;
static size_t count, capacity;
void iz_return_clear(void) {
    free(imports);
    imports = NULL;
    import_count = 0;
    free(choices);
    choices = NULL;
    count = capacity = 0;
}
size_t iz_return_count(void) {
    return count;
}
const char *iz_return_choice(size_t i) {
    return i < count ? choices[i].path : NULL;
}
bool iz_return_suggested(void) {
    return count && choices[0].score && (count == 1 || choices[1].score < choices[0].score);
}
static bool add(const char *path, int score) {
    if (count == capacity) {
        size_t next = capacity ? capacity * 2 : 16;
        Choice *v = realloc(choices, next * sizeof *v);
        if (!v) return false;
        choices = v;
        capacity = next;
    }
    strcpy(choices[count].path, path);
    choices[count++].score = score;
    return true;
}
static int compare_choices(const void *l, const void *r) {
    const Choice *a = l, *b = r;
    return a->score != b->score ? b->score - a->score : strcasecmp(a->path, b->path);
}
static bool scan(const char *root, int mask, uint64_t id, const char *suggest, int depth,
                 const char *wanted, char *matched) {
    if (depth > 24) return true;
    if (depth == 0 && kind(root) != 1) return kind(root) == 0;
    DIR *d = opendir(root);
    if (!d) return errno == ENOENT;
    bool ok = true;
    while (!matched || !*matched) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            if (errno) ok = false;
            break;
        }
        char p[256];
        if (*e->d_name == '.' || !join(p, sizeof p, root, e->d_name) || kind(p) != 1) continue;
        if (iz_library_switch1_import_dir(e->d_name)) {
            char stage[256];
            if (library_path(p, false, true) && iz_layered_import_stage(p, stage)) {
                if (matched) {
                    if (!strcmp(stage, wanted)) strcpy(matched, p);
                    continue;
                }
                Import *next = realloc(imports, (import_count + 1) * sizeof *next);
                if (!next) {
                    ok = false;
                    break;
                }
                imports = next;
                strcpy(imports[import_count].stage, stage);
                strcpy(imports[import_count++].folder, p);
            }
            continue;
        }
        if (!component(e->d_name)) continue;
        const int m = members(p);
        if (m < 0) {
            ok = false;
            break;
        }
        if (m & 3) continue; // already holds game code; never descend into its per-game data
        if (!matched && destination(p, mask)) {
            int score = !strcasecmp(p, suggest) ? 2 : (id && folder_title(p) == id);
            if (!add(p, score)) {
                ok = false;
                break;
            }
        } else if (!m && !scan(p, mask, id, suggest, depth + 1, wanted, matched)) {
            ok = false;
            break;
        }
    }
    return closedir(d) == 0 && ok;
}
// Locate an older prepared copy's source by its full import identity. The
// search shares the library roots and directory exclusions used by recovery.
bool iz_find_prepared_import(const char *prepared, char imported[256]) {
    char root[144];
    imported[0] = 0;
    for (size_t i = 0; iz_library_roots[i] && !*imported; ++i) {
        if (join(root, sizeof root, "sdmc:", iz_library_roots[i]))
            scan(root, 0, 0, NULL, 0, prepared, imported);
    }
    return *imported != 0;
}

bool iz_return_choices(uint64_t donor) {
    iz_return_clear();
    char at[96], suggest[256], root[144];
    source_dir(at, donor);
    if (iz_return_detect(donor) != 1) return false;
    uint64_t id = title_from(at);
    if (id == donor) id = 0;
    ini_home(at, suggest);
    int m = members(at);
    if (m < 0) return false;
    for (size_t i = 0; iz_library_roots[i]; ++i) {
        if (!join(root, sizeof root, "sdmc:", iz_library_roots[i]) || !scan(root, m, id, suggest, 0, NULL, NULL)) return false;
    }
    if (!scan(NATIVE, m, id, suggest, 0, NULL, NULL)) return false;
    for (size_t j = 0; j < import_count; ++j) {
        if (strcasecmp(suggest, imports[j].folder)) continue;
        for (size_t i = 0; i < count; ++i)
            if (!strcasecmp(choices[i].path, imports[j].stage)) choices[i].score = 2;
    }
    if (count > 1) qsort(choices, count, sizeof *choices, compare_choices);
    return true;
}
bool iz_return_new_home(const char *name, char home[256]) {
    return component(name) && join(home, 256, GAMES, name) && kind(home) == 0;
}
bool iz_return_pending(void) {
    return kind(RECORD) != 0 || kind(IZ_PRIOR_FILE_RETURN) != 0;
}
static bool directory(const char *p) {
    return !mkdir(p, 0777) || (errno == EEXIST && kind(p) == 1);
}
static bool claim_name(char out[384], const ReturnRecord *r) {
    return snprintf(out, 384, "%s/.brerun-return-%016" PRIx64 "-%" PRIu32, r->home, r->donor, r->serial) < 384;
}
static bool matching_entry(const struct stat *before, const struct stat *after) {
    return (before->st_mode & S_IFMT) == (after->st_mode & S_IFMT) && before->st_dev == after->st_dev &&
           before->st_ino == after->st_ino && before->st_size == after->st_size &&
           before->st_mtime == after->st_mtime && before->st_ctime == after->st_ctime;
}
static FILE *open_return_file(const char *path, const struct stat *expected) {
    int flags = O_RDONLY | O_NONBLOCK;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(path, flags);
    if (fd < 0) return NULL;
    struct stat actual;
    FILE *f = NULL;
    if (!fstat(fd, &actual) && S_ISREG(actual.st_mode) && matching_entry(expected, &actual)) f = fdopen(fd, "rb");
    if (!f) close(fd);
    return f;
}

static size_t read_return_bytes(const char *path, void *bytes, size_t capacity) {
    struct stat before, after;
    if (lstat(path, &before) || !S_ISREG(before.st_mode)) return 0;
    FILE *f = open_return_file(path, &before);
    if (!f) return 0;
    const size_t size = fread(bytes, 1, capacity, f);
    const bool ok = fgetc(f) == EOF && !ferror(f) && !fstat(fileno(f), &after) && matching_entry(&before, &after);
    return !fclose(f) && ok ? size : 0;
}

static bool sealed_return(const ReturnRecord *r) {
    return !memcmp(r->magic, "NX2RET3", 8);
}

static bool read_record_bytes(const char *path, ReturnRecord *r) {
    *r = (ReturnRecord){0};
    const size_t size = read_return_bytes(path, r, sizeof *r);
    const bool version = size == offsetof(ReturnRecord, nonce) ? !memcmp(r->magic, "NX2RET1", 8) :
        size == sizeof *r && r->nonce && (!memcmp(r->magic, "NX2RET2", 8) || sealed_return(r));
    return version;
}

static bool sync_return_directory(const char *path) {
#ifdef __SWITCH__
    (void)path;
    return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
#else
    const int fd = open(path, O_RDONLY | O_DIRECTORY);
    if (fd < 0) return false;
    const bool synced = !fsync(fd);
    return !close(fd) && synced;
#endif
}

static bool sync_return_parent(const char *path) {
#ifdef __SWITCH__
    return sync_return_directory(path);
#else
    char folder[512];
    const char *leaf = strrchr(path, '/');
    if (!leaf || (size_t)(leaf - path) >= sizeof folder) return false;
    memcpy(folder, path, leaf - path);
    folder[leaf - path] = 0;
    return sync_return_directory(folder);
#endif
}

static bool sync_return_move(const char *from, const char *to) {
#ifdef __SWITCH__
    (void)to;
    return sync_return_parent(from);
#else
    return sync_return_parent(from) && sync_return_parent(to);
#endif
}

bool iz_return_move_file(const char *from, const char *to) {
    return checked_kind(from) == 2 && sync_return_move(from, to) &&
           iz_sd_rename_no_replace(from, to, false) && sync_return_move(from, to);
}

bool iz_return_retain_file(const char *path, const char *claim, const char *group) {
    const int file = checked_kind(path);
    if (!file) return true;
    char kept[512];
    const char *leaf = strrchr(path, '/');
    if (file != 2 || !leaf) return false;
    const int length = snprintf(kept, sizeof kept, "%s/.retained-%s-%s", claim, group, leaf + 1);
    return length > 0 && (size_t)length < sizeof kept && iz_return_move_file(path, kept);
}

static bool record_matches(const char *path, const ReturnRecord *r) {
    ReturnRecord written;
    return read_record_bytes(path, &written) && !memcmp(r, &written, sizeof *r);
}

static bool publish_return_bytes(const char *path, const ReturnRecord *r, const void *bytes, size_t size) {
    unsigned char checked[sizeof(ReturnPart)];
    if (size > sizeof checked) return false;
    if (kind(path) != 0) return false;
    // Reserve a fresh name instead of removing a legacy temp or one owned
    // by another caller. The visible record is the only name acted on.
    for (unsigned attempt = 0; attempt < 128; ++attempt) {
        char tmp[576];
        const int length = snprintf(tmp, sizeof tmp, "%s.tmp-%016" PRIx64 "-%" PRIu32 "-%u",
                                    path, r->donor, r->serial, attempt);
        if (length < 0 || (size_t)length >= sizeof tmp) return false;
        const int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            return false;
        }
        const bool ok = write(fd, bytes, size) == (ssize_t)size && !fsync(fd);
        return !close(fd) && ok && read_return_bytes(tmp, checked, size) == size &&
               !memcmp(checked, bytes, size) && iz_sd_rename_no_replace(tmp, path, false) &&
               sync_return_parent(path);
    }
    return false;
}

static bool publish_record(const char *path, const ReturnRecord *r) {
    return publish_return_bytes(path, r, r, sizeof *r);
}

static bool return_proof_path(char path[512], const char *tree, const char *role, const ReturnRecord *r) {
    const int length = snprintf(path, 512, "%s/.brerun-return-%s-%016" PRIx64, tree, role, r->nonce);
    return length > 0 && length < 512;
}

static bool prepare_return_proof(const char *tree, const char *role, const ReturnRecord *r) {
    char path[512];
    if (!return_proof_path(path, tree, role, r)) return false;
    return kind(path) == 0 ? publish_record(path, r) : record_matches(path, r) && sync_return_parent(path);
}

static bool verify_return_proof(const char *tree, const char *role, const ReturnRecord *r) {
    char path[512];
    return return_proof_path(path, tree, role, r) && record_matches(path, r);
}

static void discard_return_proof(const char *tree, const char *role, const ReturnRecord *r) {
    char path[512];
    if (return_proof_path(path, tree, role, r) && record_matches(path, r)) unlink(path);
}

static bool sync_return_payload(const ReturnRecord *r, const char *claim) {
#ifdef __SWITCH__
    (void)r;
    return sync_return_directory(claim);
#else
    char exefs[512];
    if ((r->mask & 1) && (!join(exefs, sizeof exefs, r->home, "exefs") || !sync_return_directory(exefs)))
        return false;
    return sync_return_directory(CONTENT) && sync_return_directory(claim) && sync_return_directory(r->home) &&
           (!r->image[0] || sync_return_parent(r->image));
#endif
}
static bool borrowed(const char *home) {
    char p[320], line[128];
    bool yes = false;
    if (!under(home, NATIVE) || !join(p, sizeof p, home, "info.txt") || kind(p) != 2) return false;
    FILE *f = fopen(p, "r");
    if (!f) return false;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, "borrow_romfs=1")) yes = true;
    }
    fclose(f);
    return yes;
}
static bool valid_image_target(const ReturnRecord *r) {
    if (!memchr(r->image, 0, sizeof r->image)) return false;
    if (!r->image[0]) return true;
    char parent[512], stage[256];
    strcpy(parent, r->image);
    char *cut = strrchr(parent, '/');
    if (!cut || strcmp(cut, "/romfs.bin")) return false;
    *cut = 0;
    if (!iz_library_switch1_import_dir(parent) || !library_path(parent, false, true)) return false;
    cut = strrchr(parent, '/');
    if (!cut || strncmp(parent, "sdmc:/", 6) || !iz_library_game_path(parent + 6)) return false;
    // The title and import fingerprint must still match the selected prepared copy.
    return iz_layered_import_stage(parent, stage) && !strcmp(stage, r->home);
}
static bool read_record(const char *path, ReturnRecord *r) {
    return read_record_bytes(path, r) &&
           memchr(r->home, 0, sizeof r->home) && home_path(r->home, false) &&
           valid_image_target(r) && r->donor && (r->mask & 3) && !(r->mask >> PARTS) && r->serial < 10000 &&
           r->kept <= 1 && r->overlay <= 1;
}
static bool move_once(const char *from, const char *to) {
    const int src = checked_kind(from), dst = checked_kind(to);
    if (src < 0 || dst < 0 || (!!src) == (!!dst)) return false;
    return dst || iz_sd_rename_no_replace(from, to, src == 1);
}
static bool sync_descriptors(const char *claim, const char *exefs) {
#ifdef __SWITCH__
    (void)exefs;
    return sync_return_directory(claim);
#else
    return sync_return_directory(claim) && sync_return_directory(exefs);
#endif
}
static bool rename_descriptor(const char *from, const char *to, const char *claim, const char *exefs) {
    return iz_sd_rename_no_replace(from, to, false) && sync_descriptors(claim, exefs);
}
static bool original_descriptor(const char *claim, const char *ex, const char *home, uint64_t donor) {
    char active[512], native[512], flow[512], marker[512];
    char retained_native[512], retained_flow[512], retained_marker[512];
    if (!join(active, sizeof active, ex, "main.npdm") || !join(native, sizeof native, claim, NATIVE_NPDM_BACKUP) ||
        !join(flow, sizeof flow, ex, FLOW_NPDM_BACKUP) || !join(marker, sizeof marker, ex, FLOW_NPDM_MARKER) ||
        !join(retained_native, sizeof retained_native, claim, ".retained-main.npdm") ||
        !join(retained_flow, sizeof retained_flow, claim, ".retained-main.npdm.nx2-flow") ||
        !join(retained_marker, sizeof retained_marker, claim, ".retained-main.npdm.nx2-mark")) return false;
    const int native_saved = checked_kind(native), flow_saved = checked_kind(flow), marked = checked_kind(marker);
    if ((native_saved != 0 && native_saved != 2) || (flow_saved != 0 && flow_saved != 2) ||
        (marked != 0 && marked != 2)) return false;
    const bool unwind_flow = flow_saved || marked;
    if (!native_saved && !unwind_flow) return true;
    const int installed = checked_kind(active);
    if (installed != 0 && installed != 2) return false;
    const bool marker_only = marked && !flow_saved;
    const bool retire_native = native_saved && installed;
    const int prior_native = checked_kind(retained_native);
    bool keep_installed = false;
    if (marker_only && !native_saved && installed && prior_native) {
        // Older BreRun could restore the Flow original and leave the marker.
        // Its one retained descriptor is also used for an outer donor swap.
        const uint64_t expected = folder_title(home), current = descriptor_title(active);
        if (prior_native != 2 || !expected || iz_layered_donor_is_self(expected, donor)) return false;
        keep_installed = iz_layered_donor_is_self(expected, current);
        if (!keep_installed && !iz_layered_donor_is_self(donor, current)) return false;
    }
    const bool retire_flow = unwind_flow && (native_saved || installed) && !keep_installed;
    if ((retire_native && prior_native != 0) ||
        (retire_flow && checked_kind(retained_flow) != 0) ||
        (marked && checked_kind(retained_marker) != 0)) return false;
    if (marked) {
        struct stat st;
        if (lstat(marker, &st) || !S_ISREG(st.st_mode) || st.st_size != 0) return false;
    }
    if (flow_saved) {
        const uint64_t expected = folder_title(home), inner = descriptor_title(flow);
        const char *alternate = native_saved ? native : installed ? active : retained_flow;
        if (expected && inner && !iz_layered_donor_is_self(expected, inner) &&
            iz_layered_donor_is_self(expected, descriptor_title(alternate))) return false;
    }
    // BreRun's newer backup lives outside ExeFS. Unwind it before the
    // older Flow substitution stored inside the moved ExeFS directory.
    if (!sync_descriptors(claim, ex)) return false;
    if (native_saved && ((retire_native && !rename_descriptor(active, retained_native, claim, ex)) ||
                         !rename_descriptor(native, marker_only ? retained_flow : active, claim, ex))) return false;
    if (!unwind_flow) return true;
    if (retire_flow && !(marker_only && native_saved) && !rename_descriptor(active, retained_flow, claim, ex)) return false;
    // Once the game's own descriptor is reinstated, the marker must be absent.
    // With only a marker, the original game did not have a descriptor.
    if (marked && !rename_descriptor(marker, retained_marker, claim, ex)) return false;
    return !flow_saved || rename_descriptor(flow, active, claim, ex);
}

#include "file_return_digest.inc"

static bool part_proof_path(char path[512], const char *claim, const ReturnRecord *r, unsigned part) {
    const int size = snprintf(path, 512, "%s/.brerun-return-part-%u-%016" PRIx64, claim, part, r->nonce);
    return size > 0 && size < 512;
}

static bool prepare_return_exefs(const char *claim, const char *from, const ReturnRecord *record,
                                 IzRestoreExecutables restore) {
    if (!original_descriptor(claim, from, record->home, record->donor) || !restore(from, record->home)) return false;
#ifdef __SWITCH__
    return sync_return_directory(claim);
#else
    return sync_return_directory(from) && sync_return_directory(claim) && sync_return_directory(record->home);
#endif
}

static bool move_return_part(const ReturnRecord *r, const char *claim, unsigned index, const char *from, const char *to,
                             IzRestoreExecutables restore, ReturnPart *proof) {
    const int src = checked_kind(from), dst = checked_kind(to);
    if (src < 0 || dst < 0 || (!!src) == (!!dst)) return false;
    char receipt[512];
    if (!part_proof_path(receipt, claim, r, index)) return false;
    const int recorded = checked_kind(receipt);
    unsigned char digest[RETURN_DIGEST_BYTES];
    struct stat hashed, current;
    if (recorded == 2) {
        // Never reconstruct evidence from a destination that might have been substituted.
        if (read_return_bytes(receipt, proof, sizeof *proof) != sizeof *proof ||
            memcmp(&proof->record, r, sizeof *r) || proof->part != index ||
            !hash_return_payload(src ? from : to, src ? src : dst, digest, &hashed) ||
            memcmp(proof->digest, digest, sizeof digest))
            return false;
        if (!src) return true;
        if (!sync_return_parent(receipt)) return false;
    } else {
        if (recorded || !src || (!index && src == 1 && !prepare_return_exefs(claim, from, r, restore))) return false;
        *proof = (ReturnPart){.record = *r, .part = index};
        if (!hash_return_payload(from, src, proof->digest, &hashed) ||
            !publish_return_bytes(receipt, r, proof, sizeof *proof)) return false;
    }
    return !lstat(from, &current) && matching_entry(&hashed, &current) && iz_sd_rename_no_replace(from, to, src == 1);
}

static void discard_part_proof(const char *claim, const ReturnRecord *record, unsigned index, const ReturnPart *proof) {
    char path[512];
    ReturnPart visible;
    if (part_proof_path(path, claim, record, index) && read_return_bytes(path, &visible, sizeof visible) == sizeof visible &&
        !memcmp(proof, &visible, sizeof visible)) unlink(path);
}

static bool defer_return_for_open_donor(uint64_t donor, char *message, size_t size) {
    if (!iz_layered_donor_is_self(donor, iz_other_running_program())) return false;
    snprintf(message, size, "%s", IZ_RECOVERY_DONOR_OPEN);
    return true;
}

bool iz_return_resume(IzRestoreExecutables restore, char *msg, size_t size) {
    ReturnRecord r;
    const int active_record = kind(RECORD), prior_record = kind(IZ_PRIOR_FILE_RETURN);
    const char *path = active_record ? RECORD : IZ_PRIOR_FILE_RETURN;
    if (!((active_record == 2 && !prior_record) || (!active_record && prior_record == 2)) ||
        !read_record(path, &r)) {
        snprintf(msg, size, "Could not verify the file recovery record. Check the microSD before retrying.");
        return false;
    }
    if (defer_return_for_open_donor(r.donor, msg, size)) return false;
    char at[96], held[112], claim[384], from[512], to[512];
    ReturnPart proofs[PARTS];
    const bool sealed = sealed_return(&r);
    const char *blocked_part = NULL;
    source_dir(at, r.donor);
    snprintf(held, sizeof held, "%s.kept", at);
    claim_name(claim, &r);
    if (!sync_return_parent(path)) goto blocked;
    // Claim the entire source with one same-volume rename. The claim stays present until
    // we have durably finished, so a retry never mistakes the donor's returned mods for the game.
    const int staged = checked_kind(claim), active = checked_kind(at), kept = checked_kind(held);
    const bool donor_returned = staged == 1 && r.kept && active == 1 && kept == 0;
    if (r.nonce && r.kept && !verify_return_proof(donor_returned ? at : held, "donor", &r)) goto blocked;
    if (staged == 0) {
        if (active != 1 || kept != (int)r.kept || iz_return_detect(r.donor) != 1 ||
            (r.nonce && !verify_return_proof(at, "guest", &r)) ||
            !iz_sd_rename_no_replace(at, claim, true)) goto blocked;
    } else if (staged != 1 || (!donor_returned && (active != 0 || kept != (int)r.kept))) {
        goto blocked;
    }
    if (r.nonce && !verify_return_proof(claim, "guest", &r)) goto blocked;
    for (unsigned i = 0; i < PARTS; ++i) {
        if (!(r.mask & (1U << i))) continue;
        const char *target = (i == 3 && r.overlay) ? "romfs-left-in-place" : parts[i];
        blocked_part = target;
        if (!join(from, sizeof from, claim, parts[i]) || !join(to, sizeof to, r.home, target)) goto blocked;
        if (i == 2 && r.image[0]) strcpy(to, r.image);
        if (donor_returned && checked_kind(from) != 0) goto blocked;
        if (sealed) {
            if (!move_return_part(&r, claim, i, from, to, restore, &proofs[i])) goto blocked;
        } else {
            if (i == 0 && kind(from) == 1 &&
                (!original_descriptor(claim, from, r.home, r.donor) || !restore(from, r.home))) goto blocked;
            if (!move_once(from, to)) goto blocked;
        }
    }
    blocked_part = NULL;
    if (r.kept) {
        const int backup = checked_kind(held), donor = checked_kind(at);
        if (backup == 1 && donor == 0) {
            if ((r.nonce && !verify_return_proof(held, "donor", &r)) ||
                !iz_sd_rename_no_replace(held, at, true)) goto blocked;
        } else if (backup != 0 || donor != 1) goto blocked;
        if (r.nonce && !verify_return_proof(at, "donor", &r)) goto blocked;
    } else if (checked_kind(at) != 0 || checked_kind(held) != 0)
        goto blocked;
    if (!sync_return_payload(&r, claim) || !record_matches(path, &r) || unlink(path)) goto blocked;
    // Keep ownership proof if a cut could still bring back the journal.
    if (sync_return_parent(path)) {
        if (sealed) {
            for (unsigned i = 0; i < PARTS; ++i)
                if (r.mask & (1U << i)) discard_part_proof(claim, &r, i, &proofs[i]);
        }
        if (r.nonce) {
            discard_return_proof(claim, "guest", &r);
            if (r.kept) discard_return_proof(at, "donor", &r);
        }
        rmdir(claim);
    }
    snprintf(msg, size, "Returned game files to %s. The donor's saved data was left in place.", r.home);
    return true;
blocked:
    if (blocked_part)
        snprintf(msg, size, "File recovery paused for %s at %s. Check the file or folder before retrying.", r.home, blocked_part);
    else
        snprintf(msg, size,
                 "File recovery paused for %s. Check for conflicting files or a card error, then reopen BreRun to resume.",
                 r.home);
    return false;
}
static uint64_t return_nonce(void) {
#ifdef __SWITCH__
    return randomGet64();
#else
    uint64_t value = 0;
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return 0;
    const bool ok = fread(&value, sizeof value, 1, f) == 1;
    return !fclose(f) && ok ? value : 0;
#endif
}

bool iz_return_begin(uint64_t donor, const char *home, bool create, IzRestoreExecutables restore, char *msg,
                     size_t size) {
    char at[96], held[112], claim[384];
    ReturnRecord r = {.magic = "NX2RET3", .donor = donor};
    source_dir(at, donor);
    snprintf(held, sizeof held, "%s.kept", at);
    snprintf(msg, size,
             "Recovery could not start. Check the source, destination and microSD; no game files were moved.");
    if (!donor || !home || iz_return_pending() || defer_return_for_open_donor(donor, msg, size) ||
        iz_return_detect(donor) != 1) return false;
    r.nonce = return_nonce();
    if (!r.nonce) return false;
    if (create) {
        if (!under(home, GAMES) || strchr(home + sizeof GAMES, '/') || !component(home + sizeof GAMES) ||
            !directory(IZ_SHARED_DATA) || !directory(GAMES) || !home_path(home, true) || mkdir(home, 0777))
            return false;
    }
    if (!home_path(home, false)) return false;
    const int m = members(at), k = checked_kind(held);
    if (m < 0 || !destination(home, m) || (k != 0 && k != 1)) return false;
    r.mask = (unsigned)m;
    r.kept = k == 1;
    strcpy(r.home, home);
    if ((m & (1 << 2)) && borrowed(home)) {
        for (size_t i = 0; i < import_count; ++i) {
            if (strcmp(imports[i].stage, home)) continue;
            if (r.image[0] || !join(r.image, sizeof r.image, imports[i].folder, "romfs.bin")) return false;
        }
        if (!r.image[0] || !valid_image_target(&r) || kind(r.image) != 0) {
            snprintf(msg, size,
                     "Could not verify the original shared RomFS path. Choose a new recovery folder to keep all files "
                     "together.");
            return false;
        }
    }
    r.overlay = (m & (1 << 3)) && ((m & (1 << 2)) || child(home, "romfs") == 1 || child(home, "romfs.bin") > 0);
    if (r.overlay && child(home, "romfs-left-in-place") != 0) return false;
    for (; r.serial < 10000; ++r.serial) {
        claim_name(claim, &r);
        int occupied = kind(claim);
        if (occupied < 0) return false;
        if (!occupied) break;
    }
    // Bind both original directories before publishing the operation. A retry
    // must not grant ownership to whichever directory occupies a path later.
    if (r.serial == 10000 || !directory("sdmc:/switch") || !directory(KAIHEN_APP_ROOT) ||
        !prepare_return_proof(at, "guest", &r) || (r.kept && !prepare_return_proof(held, "donor", &r)) ||
        !publish_record(RECORD, &r)) return false;
    return iz_return_resume(restore, msg, size);
}
