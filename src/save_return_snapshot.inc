/* Included by save_backup.c. The hidden directory becomes the History entry
 * in one no-replace rename. Its receipt therefore travels with the exact tree.
 * Its name and contents bind it to the originating slot and launch. */
#include <inttypes.h>
#include <stdatomic.h>
#ifndef __SWITCH__
#include <openssl/evp.h>
#endif

#define RETURN_SEAL ".brerun-return-v1"
#define RETURN_READY ".brerun-return-verified"
enum { SEAL_CAPACITY = PATH_SIZE + 192 };

typedef struct {
    char folder[PATH_SIZE], stage[PATH_SIZE], target[PATH_SIZE], identity[PATH_SIZE + 96];
} ReturnPaths;

static bool return_parent(const char *slot, char parent[PATH_SIZE]) {
    if (strncmp(slot, "sdmc:/", 6) || strlen(slot) >= PATH_SIZE || strstr(slot + 5, "//")) return false;
    for (const unsigned char *c = (const unsigned char *)slot; *c; ++c)
        if (*c < 32 || *c == 127) return false;
    strcpy(parent, slot);
    char *end = strrchr(parent, '/');
    if (!end || end <= parent + 5) return false;
    *end = 0;
    for (char *part = parent + 6; *part;) {
        char *next = strchr(part, '/');
        if (next) *next = 0;
        struct stat st;
        bool ok = *part && strcmp(part, ".") && strcmp(part, "..") && !strpbrk(part, "\\:") && !lstat(parent, &st) &&
                  S_ISDIR(st.st_mode);
        if (next) *next = '/';
        if (!ok) return false;
        if (!next) break;
        part = next + 1;
    }
    return true;
}

static bool return_paths(ReturnPaths *p, const char *slot, uint64_t attempt, uint64_t nonce) {
    if (!slot || !*slot || !attempt || !nonce || strlen(slot) >= PATH_SIZE || strpbrk(slot, "\r\n\t")) return false;
    const char *name = strrchr(slot, '/');
    if (!name || !iz_layered_slot_number(name + 1)) return false;
    char leaf[64], pending[80], parent[PATH_SIZE];
    if (!return_parent(slot, parent)) return false;
    snprintf(leaf, sizeof leaf, "return-%016" PRIx64 "-%016" PRIx64 "-000", attempt, nonce);
    snprintf(pending, sizeof pending, ".pending-%s", leaf);
    snprintf(p->identity, sizeof p->identity, "BreRun returned slot v1\n%s\n%s\n", slot, leaf);
    return iz_game_slot_backups(slot, p->folder, sizeof p->folder) && join(p->target, p->folder, leaf) &&
           join(p->stage, p->folder, pending);
}

/* SHA-256 covers ordered type, size, escaped relative path, then exactly
 * that many file bytes. Directory records preserve empty directories. */
static bool inventory_digest_checked(const char *root, const ExportInventory *list, unsigned char *buf,
                                     char out[65], const atomic_bool *stop) {
    unsigned char digest[32];
    bool ok = true;
#ifdef __SWITCH__
    Sha256Context sha;
    sha256ContextCreate(&sha);
#define RETURN_HASH(data, length) (sha256ContextUpdate(&sha, (data), (length)), true)
#else
    EVP_MD_CTX *sha = EVP_MD_CTX_new();
    ok = sha && EVP_DigestInit_ex(sha, EVP_sha256(), NULL) == 1;
#define RETURN_HASH(data, length) (EVP_DigestUpdate(sha, (data), (length)) == 1)
#endif
    for (size_t i = 0; ok && i < list->count; ++i) {
        if (stop && atomic_load(stop)) { ok=false; break; }
        const ExportEntry *entry = &list->entries[i];
        char row[EXPORT_ROW_SIZE], path[PATH_SIZE];
        size_t size = export_row(entry, row);
        ok = RETURN_HASH(row, size);
        if (!ok || entry->directory) continue;
        int n = snprintf(path, sizeof path, "%s/%s", root, entry->relative);
        FILE *f = n > 0 && n < (int)sizeof path ? snapshot_open_read(path) : NULL;
        if (!f) {
            ok = false;
            break;
        }
        off_t left = entry->size;
        while (ok && left > 0) {
            size_t want = left > BUFFER_SIZE ? BUFFER_SIZE : (size_t)left;
            ok = (!stop || !atomic_load(stop)) && fread(buf, 1, want, f) == want && RETURN_HASH(buf, want);
            left -= (off_t)want;
        }
        ok = ok && fgetc(f) == EOF && !ferror(f);
        if (fclose(f)) ok = false;
    }
#undef RETURN_HASH
#ifdef __SWITCH__
    if (ok) sha256ContextGetHash(&sha, digest);
#else
    unsigned length = 0;
    ok = ok && EVP_DigestFinal_ex(sha, digest, &length) == 1 && length == sizeof digest;
    EVP_MD_CTX_free(sha);
#endif
    if (ok) {
        static const char hex[] = "0123456789abcdef";
        for (size_t i = 0; i < sizeof digest; ++i) {
            out[2 * i] = hex[digest[i] >> 4];
            out[2 * i + 1] = hex[digest[i] & 15];
        }
        out[64] = 0;
    }
    return ok;
}

static bool inventory_digest(const char *root, const ExportInventory *list, unsigned char *buf, char out[65]) {
    return inventory_digest_checked(root,list,buf,out,NULL);
}

static bool return_digest(const char *root, ExportInventory *list, unsigned char *buf, char out[65]) {
    return capture_export_inventory(list, root, root) && inventory_digest(root, list, buf, out);
}

static bool return_directory(const char *path) {
    struct stat st;
    return !lstat(path, &st) && S_ISDIR(st.st_mode);
}

/* The format is small, exact and independent of readdir order and timestamps. */
static bool return_read_seal(const char *root, const char *identity, char digest[65]) {
    char path[PATH_SIZE], raw[SEAL_CAPACITY];
    if (!return_directory(root) || !join(path, root, RETURN_SEAL)) return false;
    FILE *f = snapshot_open_read(path);
    if (!f) return false;
    size_t n = fread(raw, 1, sizeof raw, f), prefix = strlen(identity);
    bool ok = feof(f) && !ferror(f) && n == prefix + 65 && !memcmp(raw, identity, prefix) && raw[n - 1] == '\n';
    if (fclose(f)) ok = false;
    if (!ok) return false;
    memcpy(digest, raw + prefix, 64);
    digest[64] = 0;
    return strspn(digest, "0123456789abcdef") == 64;
}

static bool return_ready(const char *tree, time_t *when) {
    char path[PATH_SIZE];
    struct stat st;
    uint64_t count = 0;
    if (!join(path, tree, RETURN_READY) || lstat(path, &st) || !S_ISDIR(st.st_mode) ||
        !expected_entry_count(path, &count) || count)
        return false;
    if (when) *when = st.st_mtime;
    return true;
}

bool iz_return_snapshot_published(const char *slot, uint64_t attempt, uint64_t nonce) {
    ReturnPaths p;
    char digest[65];
    return return_paths(&p, slot, attempt, nonce) && return_directory(p.folder) &&
           return_read_seal(p.target, p.identity, digest) && return_ready(p.target, NULL);
}

static bool returned_history_name(const char *name) {
    return strlen(name) == 44 && !strncmp(name, "return-", 7) && strspn(name + 7, "0123456789abcdef") == 16 &&
           name[23] == '-' && strspn(name + 24, "0123456789abcdef") == 16 && !strcmp(name + 40, "-000") &&
           strtoull(name + 7, NULL, 16) && strtoull(name + 24, NULL, 16);
}

static bool read_returned_history_seal(const char *path, const char *name, char digest[65], time_t *when) {
    const char *end = strrchr(path, '/');
    char folder[PATH_SIZE], slot[PATH_SIZE];
    if (!end || (size_t)(end - path) >= sizeof folder) return false;
    memcpy(folder, path, end - path); folder[end - path] = 0;
    if (!iz_game_backup_slot(folder, slot, sizeof slot)) return false;
    ReturnPaths p;
    return return_paths(&p, slot, strtoull(name + 7, NULL, 16), strtoull(name + 24, NULL, 16)) &&
           !strcmp(p.target, path) && return_directory(p.folder) && return_read_seal(path, p.identity, digest) &&
           return_ready(path, when);
}

/* The seal is inside its published generation. History can date this
 * verification without loading save files on the card's summary screen. */
static bool returned_history_time(const char *path, const char *name, time_t *when) {
    char digest[65];
    return read_returned_history_seal(path, name, digest, when);
}

static bool exact_save_root(const char *root, const ExportInventory *list, uint64_t expected) {
    uint64_t actual = 0;
    for (size_t i = 0; i < list->count; ++i)
        if (!strchr(list->entries[i].relative, '/')) ++expected;
    return expected_entry_count(root, &actual) && actual == expected;
}

static bool return_check_tree(const char *root, const char *digest, unsigned char *buf, bool with_receipt) {
    ExportInventory list = {0};
    char actual[65];
    const unsigned metadata = with_receipt ? (return_ready(root, NULL) ? 2 : 1) : 0;
    bool ok = return_digest(root, &list, buf, actual) && exact_save_root(root, &list, metadata) &&
              !strcmp(actual, digest);
    free_export_inventory(&list);
    return ok;
}

static bool read_restore_snapshot_seal(const char *path, char digest[65]) {
    digest[0] = 0;
    if (iz_save_snapshot_unconfirmed(path)) return false;
    const char *leaf = strrchr(path, '/');
    const char *name = leaf ? leaf + 1 : path;
    if (returned_history_name(name)) return read_returned_history_seal(path, name, digest, NULL);
    // Old snapshots have no seal. A renamed or misplaced returned snapshot still needs its proof.
    const char *const markers[] = { RETURN_SEAL, RETURN_READY };
    for (size_t i = 0; i < sizeof markers / sizeof markers[0]; ++i) {
        char marker[PATH_SIZE];
        struct stat st;
        if (!join(marker, path, markers[i]) || !lstat(marker, &st) || errno != ENOENT) return false;
    }
    return true;
}

static bool restored_snapshot_matches_seal(const char *root, const char *digest) {
    if (!*digest) return true;
    unsigned char *buf = malloc(BUFFER_SIZE);
    const bool ok = buf && return_check_tree(root, digest, buf, false);
    free(buf);
    return ok;
}

static void return_space(bool *full) {
    if (errno == ENOSPC) *full = true;
}

static bool return_write_all(int fd, const void *bytes, size_t n, bool *full) {
    const unsigned char *p = bytes;
    while (n) {
        ssize_t written = write(fd, p, n);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) {
            if (written < 0) return_space(full);
            return false;
        }
        p += written;
        n -= (size_t)written;
    }
    return true;
}

/* Publish the binding before copying the first save byte. A power cut during
 * construction leaves at most a tiny uniquely named claim, never an ambiguous
 * fixed staging directory or a second visible snapshot. */
static bool return_claim(const ReturnPaths *p, const char *digest, bool *full) {
    char claim[PATH_SIZE], seal[PATH_SIZE], data[SEAL_CAPACITY];
    if (!create_staging_directory(claim, p->folder, ".return-claim-")) {
        return_space(full);
        return false;
    }
    bool own = false, ok = join(seal, claim, RETURN_SEAL);
    int fd = ok ? open(seal, O_CREAT | O_EXCL | O_WRONLY, 0666) : -1;
    if (fd < 0) {
        return_space(full);
        ok = false;
    } else {
        own = true;
        size_t n = (size_t)snprintf(data, sizeof data, "%s%s\n", p->identity, digest);
        ok = n < sizeof data && return_write_all(fd, data, n, full) && !fsync(fd);
        if (!ok) return_space(full);
        if (close(fd)) {
            return_space(full);
            ok = false;
        }
    }
    if (ok) {
        ok = sync_save_directory(claim) && publish_new_directory(claim, p->stage);
        if (!ok)
            return_space(full);
        else {
            ok = sync_save_directory(p->folder);
            if (!ok) return_space(full);
            return ok;
        }
    }
    if (own) unlink(seal);
    rmdir(claim);
    return false;
}

/* Resume by comparing the existing prefix. Never truncate a foreign or
 * damaged file in a previously claimed stage. Concurrent identical writes
 * use explicit offsets, with independent verification before publication. */
static bool return_copy(const char *from, const char *to, off_t length, unsigned char *buf, bool *full) {
    FILE *source = snapshot_open_read(from);
    if (!source) return false;
    struct stat st;
    bool exists = !lstat(to, &st);
    bool ok = exists ? S_ISREG(st.st_mode) && st.st_size >= 0 && st.st_size <= length : errno == ENOENT;
    off_t prefix = exists && ok ? st.st_size : 0;
    FILE *prior = ok && exists ? snapshot_open_read(to) : NULL;
    if (exists && !prior) ok = false;
    for (off_t pos = 0; ok && pos < prefix;) {
        size_t n = prefix - pos > BUFFER_SIZE ? BUFFER_SIZE : (size_t)(prefix - pos);
        ok = fread(buf, 1, n, source) == n && fread(buf + BUFFER_SIZE, 1, n, prior) == n &&
             !memcmp(buf, buf + BUFFER_SIZE, n);
        pos += (off_t)n;
    }
    if (prior && fclose(prior)) ok = false;
    // A previous process may have written a complete file and exited before
    // fsync. Also flush the verified, complete prefix on a resumed attempt.
    if (ok) {
        int flags = exists ? O_WRONLY : O_CREAT | O_EXCL | O_WRONLY;
#ifdef O_NOFOLLOW
        flags |= O_NOFOLLOW;
#endif
        int fd = open(to, flags, 0666);
        if (fd < 0) {
            return_space(full);
            ok = false;
        } else {
            struct stat actual;
            ok = !fstat(fd, &actual) && S_ISREG(actual.st_mode) && actual.st_size == prefix &&
                 (!exists || (actual.st_dev == st.st_dev && actual.st_ino == st.st_ino)) &&
                 lseek(fd, prefix, SEEK_SET) == prefix;
            for (off_t pos = prefix; ok && pos < length;) {
                size_t n = length - pos > BUFFER_SIZE ? BUFFER_SIZE : (size_t)(length - pos);
                ok = fread(buf, 1, n, source) == n;
                if (ok) ok = return_write_all(fd, buf, n, full);
                pos += (off_t)n;
            }
            if (ok && fsync(fd)) {
                return_space(full);
                ok = false;
            }
            if (close(fd)) {
                return_space(full);
                ok = false;
            }
        }
    }
    ok = ok && fgetc(source) == EOF && !ferror(source);
    if (fclose(source)) ok = false;
    return ok;
}

static bool return_fill(const ReturnPaths *p, const char *slot, const ExportInventory *list, unsigned char *buf,
                        bool *full) {
    for (size_t i = 0; i < list->count; ++i) {
        const ExportEntry *e = &list->entries[i];
        char source[PATH_SIZE], target[PATH_SIZE];
        if (snprintf(source, sizeof source, "%s/%s", slot, e->relative) >= (int)sizeof source ||
            snprintf(target, sizeof target, "%s/%s", p->stage, e->relative) >= (int)sizeof target)
            return false;
        if (e->directory) {
            if (mkdir(target, 0777) && (errno != EEXIST || !return_directory(target))) {
                return_space(full);
                return false;
            }
        } else if (!return_copy(source, target, e->size, buf, full))
            return false;
    }
#ifndef __SWITCH__
    for (size_t i = list->count; i > 0; --i) {
        if (!list->entries[i - 1].directory) continue;
        char path[PATH_SIZE];
        if (snprintf(path, sizeof path, "%s/%s", p->stage, list->entries[i - 1].relative) >= (int)sizeof path ||
            !sync_save_directory(path)) {
            return_space(full);
            return false;
        }
    }
#endif
    if (!sync_save_directory(p->stage)) {
        return_space(full);
        return false;
    }
    return true;
}

static IzSaveBackupResult return_snapshot(const char *slot, const ReturnPaths *p, unsigned char *buf, bool *full) {
    struct stat st;
    char digest[65], saved[65];
    bool folder = !lstat(p->folder, &st);
    if (folder ? !S_ISDIR(st.st_mode) : errno != ENOENT) return IZ_SAVE_BACKUP_ERROR;
    if (folder && !lstat(p->target, &st)) {
        if (!return_read_seal(p->target, p->identity, saved) || !return_ready(p->target, NULL) ||
            !return_check_tree(p->target, saved, buf, true))
            return IZ_SAVE_BACKUP_ERROR;
        if (!sync_save_directory(p->folder)) {
            return_space(full);
            return IZ_SAVE_BACKUP_ERROR;
        }
        return IZ_SAVE_BACKUP_DONE;
    }
    if (folder && errno != ENOENT) return IZ_SAVE_BACKUP_ERROR;
    bool pending = folder && !lstat(p->stage, &st);
    if ((folder && !pending && errno != ENOENT) || (pending && !return_read_seal(p->stage, p->identity, saved)))
        return IZ_SAVE_BACKUP_ERROR;
    if (pending && return_ready(p->stage, NULL)) {
        if (!return_check_tree(p->stage, saved, buf, true)) return IZ_SAVE_BACKUP_ERROR;
        if (!publish_new_directory(p->stage, p->target) || !sync_save_directory(p->folder)) {
            return_space(full);
            return IZ_SAVE_BACKUP_ERROR;
        }
        return IZ_SAVE_BACKUP_DONE;
    }
    if (lstat(slot, &st)) return !pending && errno == ENOENT ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
    if (!S_ISDIR(st.st_mode)) return IZ_SAVE_BACKUP_ERROR;
    ExportInventory list = {0};
    IzSaveBackupResult result = IZ_SAVE_BACKUP_ERROR;
    if (!return_digest(slot, &list, buf, digest) || (pending && strcmp(digest, saved))) goto done;
    bool files = false;
    for (size_t i = 0; i < list.count; ++i)
        if (!list.entries[i].directory) {
            files = true;
            break;
        }
    if (!files) {
        result = IZ_SAVE_BACKUP_EMPTY;
        goto done;
    }
    char backup_root[PATH_SIZE];
    if (!return_parent(p->folder, backup_root)) goto done;
    if (!folder && mkdir(p->folder, 0777) && (errno != EEXIST || !return_directory(p->folder))) {
        return_space(full);
        goto done;
    }
    // A previous attempt can leave the slot backup directory visible after its
    // parent's flush failed. Confirm the parent before creating a snapshot claim.
    if (!pending && !sync_save_directory(backup_root)) {
        return_space(full);
        goto done;
    }
    if (!pending && !return_claim(p, digest, full)) goto done;
    if (!return_fill(p, slot, &list, buf, full) || !return_check_tree(p->stage, digest, buf, true)) goto done;
    // Detect a live source changing between capture and the end of copying.
    free_export_inventory(&list);
    list = (ExportInventory){0};
    if (!return_digest(slot, &list, buf, saved) || strcmp(saved, digest)) goto done;
    char ready[PATH_SIZE];
    if (!join(ready, p->stage, RETURN_READY) || mkdir(ready, 0777) || !sync_save_directory(p->stage) ||
        !publish_new_directory(p->stage, p->target) || !sync_save_directory(p->folder)) {
        return_space(full);
        goto done;
    }
    result = IZ_SAVE_BACKUP_DONE;
done:
    free_export_inventory(&list);
    return result;
}

IzSaveBackupResult iz_snapshot_returned_slot(const char *slot, uint64_t attempt, uint64_t nonce, char *out_path,
                                             size_t cap) {
    static atomic_flag writer = ATOMIC_FLAG_INIT;
    ReturnPaths p;
    if (out_path && cap) *out_path = 0;
    if (!out_path || !return_paths(&p, slot, attempt, nonce) || strlen(p.target) >= cap) {
        errno = EINVAL;
        return IZ_SAVE_BACKUP_ERROR;
    }
    if (atomic_flag_test_and_set(&writer)) {
        errno = EBUSY;
        return IZ_SAVE_BACKUP_ERROR;
    }
    unsigned char *buf = malloc(2 * BUFFER_SIZE);
    bool full = false;
    IzSaveBackupResult result = buf ? return_snapshot(slot, &p, buf, &full) : IZ_SAVE_BACKUP_ERROR;
    free(buf);
    if (result == IZ_SAVE_BACKUP_DONE) strcpy(out_path, p.target);
    atomic_flag_clear(&writer);
    if (result == IZ_SAVE_BACKUP_ERROR) errno = full ? ENOSPC : EIO;
    return result;
}
