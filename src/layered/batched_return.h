// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Included by lfs_core.h. Large Switch 2 donor returns can exceed the native
// journal. Require a verified empty guest export or a verified empty
// preparation on donor-only rollback. Neither path clears a live tree. Keep
// every file under a private directory until one metadata-only publication.
// A receipt is necessary, never sufficient: verify the entire staged prefix.
#define RETURN_STAGE "/.brerun-return"
enum { RETURN_ENTRY_LIMIT = 4096, RETURN_BATCH_ENTRIES = 64 };
typedef struct {
    char *path;
    s64 bytes;  // -1 directory
} ReturnEntry;
typedef struct {
    ReturnEntry *items;
    unsigned count;
    u64 total, largest;
    bool unsupported;
} ReturnPlan;

static bool return_list(ReturnPlan *plan, char *path, size_t root, unsigned depth) {
    if (depth >= 16) {
        plan->unsupported = true;
        return false;
    }
    const size_t base = strlen(path);
    uint64_t remaining;
    DIR *dir = iz_open_save_directory(path, &remaining);
    if (!dir) return false;
    bool ok = true;
    while (ok) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &ok);
        if (!entry) break;
        const int n = snprintf(path + base, FS_MAX_PATH - base, "/%s", entry->d_name);
        struct stat st;
        if (plan->count == RETURN_ENTRY_LIMIT || strlen(path + root) + sizeof RETURN_STAGE > FS_MAX_PATH ||
            !strcmp(path + root, RETURN_STAGE)) {
            plan->unsupported = true;
            ok = false;
            break;
        }
        if (n <= 1 || (size_t)n >= FS_MAX_PATH - base || lstat(path, &st) ||
            !(S_ISDIR(st.st_mode) || (S_ISREG(st.st_mode) && st.st_size >= 0))) {
            ok = false;
            break;
        }
        ReturnEntry *item = plan->items + plan->count++;
        item->path = strdup(path + root);
        item->bytes = S_ISDIR(st.st_mode) ? -1 : st.st_size;
        if (!item->path) ok = false;
        else if (item->bytes < 0) ok = return_list(plan, path, root, depth + 1);
        else if ((u64)item->bytes > UINT64_MAX - plan->total) ok = false;
        else {
            plan->total += (u64)item->bytes;
            if ((u64)item->bytes > plan->largest) plan->largest = (u64)item->bytes;
        }
        path[base] = 0;
    }
    return !closedir(dir) && ok;
}

static int return_order(const void *a, const void *b) {
    return strcmp(((const ReturnEntry *)a)->path, ((const ReturnEntry *)b)->path);
}

static bool return_result(Result rc, const char *step) {
    if (R_SUCCEEDED(rc)) return true;
    say("saves: staged donor return %s failed, result 0x%08x\n", step, (unsigned)rc);
    return false;
}

static bool return_path(char *out, const char *base, const char *relative) {
    const int n = snprintf(out, FS_MAX_PATH, "%s%s", base, relative);
    return n > 0 && n < FS_MAX_PATH;
}

// Derive fingerprints from the same verified backup for both the published
// tree and the private tree. Neither the order of native nor FAT reads matters.
static bool return_fingerprints(const ReturnPlan *plan, const char *backup,
                                const unsigned char *expected, SaveContents *stage) {
    SaveContents actual = {0};
    bool ok = save_contents_add(stage, RETURN_STAGE, NULL);
    for (unsigned i = 0; ok && i < plan->count; i++) {
        const ReturnEntry *item = plan->items + i;
        char from[FS_MAX_PATH], into[FS_MAX_PATH];
        struct stat st;
        Sha256Context original, copy;
        const bool file = item->bytes >= 0;
        ok = return_path(from, backup, item->path) && return_path(into, RETURN_STAGE, item->path) &&
             !lstat(from, &st) && (file ? st.st_size == item->bytes && legacy_digest_file(from, &st, &original)
                                         : S_ISDIR(st.st_mode));
        if (!ok) break;
        if (file) copy = original;
        ok = save_contents_add(&actual, item->path, file ? &original : NULL) &&
             save_contents_add(stage, into, file ? &copy : NULL);
    }
    unsigned char digest[SAVE_DIGEST_SIZE];
    save_contents_finish(&actual, digest);
    return ok && !memcmp(digest, expected, sizeof digest);
}

// Only a byte-for-byte prefix of the sorted plan qualifies. Extra, missing,
// changed or renamed files (inside or outside the stage) stop recovery.
static bool return_prefix(FsFileSystem *fs, const SaveContents *stage, size_t *count) {
    SaveContents live = {0}, prefix = {0};
    copy_errors = 0;
    copy_dir(fs, "/", NULL, 0, &live);
    if (copy_errors || !live.count || live.count > stage->count ||
        !(prefix.entries = malloc(live.count * sizeof *prefix.entries))) {
        free(live.entries);
        return false;
    }
    *count = live.count - 1;
    prefix.count = live.count;
    memcpy(prefix.entries, stage->entries, live.count * sizeof *prefix.entries);
    unsigned char a[SAVE_DIGEST_SIZE], b[SAVE_DIGEST_SIZE];
    save_contents_finish(&live, a);
    save_contents_finish(&prefix, b);
    return !memcmp(a, b, sizeof a);
}

static bool return_add_entry(FsFileSystem *fs, const char *backup, const ReturnEntry *item) {
    char src[FS_MAX_PATH], dst[FS_MAX_PATH];
    if (!return_path(src, backup, item->path) || !return_path(dst, RETURN_STAGE, item->path)) return false;
    if (item->bytes < 0) return return_result(fsFsCreateDirectory(fs, dst), "mkdir");
    struct stat st;
    if (lstat(src, &st) || st.st_size != item->bytes) return false;
    FILE *in = legacy_open_regular(src, &st, false);
    if (!in) return false;
    if (lfs_copied) lfs_copied(lfs_progress_context, src);
    FsFile file;
    const bool opened = return_result(fsFsCreateFile(fs, dst, item->bytes, 0), "create") &&
                        return_result(fsFsOpenFile(fs, dst, FsOpenMode_Write, &file), "open");
    bool ok = opened;
    for (s64 at = 0; ok && at < item->bytes;) {
        const u64 left = (u64)(item->bytes - at);
        const size_t n = left < sizeof buf ? (size_t)left : sizeof buf;
        ok = fread(buf, 1, n, in) == n && return_result(fsFileWrite(&file, at, buf, n, FsWriteOption_None), "write");
        if (!ok) say("saves: staged file offset %lld, chunk %zu, size %lld\n", (long long)at, n, (long long)item->bytes);
        at += (s64)n;
    }
    if (opened) fsFileClose(&file);
    if (ok) ok = fgetc(in) == EOF && !ferror(in);
    return !fclose(in) && ok;
}

static bool return_publish(FsFileSystem *fs, const ReturnPlan *plan, const FsSaveDataInfo *user,
                           const unsigned char *expected) {
    for (unsigned i = 0; i < plan->count; ++i) {
        const ReturnEntry *item = plan->items + i;
        if (strchr(item->path + 1, '/')) continue;
        char from[FS_MAX_PATH];
        if (!return_path(from, RETURN_STAGE, item->path) ||
            !return_result(item->bytes < 0 ? fsFsRenameDirectory(fs, from, item->path)
                                           : fsFsRenameFile(fs, from, item->path), "publish")) return false;
    }
    unsigned char live[SAVE_DIGEST_SIZE];
    return return_result(fsFsDeleteDirectory(fs, RETURN_STAGE), "remove empty stage") &&
           !native_save_tree_digest(fs, live) && !memcmp(live, expected, sizeof live) &&
           account_save_current(user) && return_result(fsFsCommit(fs), "publish commit") &&
           !native_save_tree_digest(fs, live) && !memcmp(live, expected, sizeof live);
}

// Query allocation information before taking the writable mount.
static u64 return_journal(const FsSaveDataInfo *user) {
    FsSaveDataExtraData extra = {0};
    Result rc = fsReadSaveDataFileSystemExtraDataBySaveDataSpaceId(&extra, sizeof extra,
                                                                   FsSaveDataSpaceId_User, user->save_data_id);
    if (!return_result(rc, "read journal size") || extra.journal_size <= 0) return 0;
    return (u64)extra.journal_size;
}

// 0 keeps the ordinary single transaction. Once staging starts there is no
// fallback to clearing the native tree, even if a receipt is lost.
static int return_large_save(FsFileSystem *fs, const FsSaveDataInfo *user, const char *profile,
                             const char *backup, const unsigned char *expected,
                             const unsigned char *displaced, const unsigned char *live, u64 journal) {
    unsigned char empty[SAVE_DIGEST_SIZE];
    save_contents_finish(&(SaveContents){0}, empty);
    if (memcmp(displaced, empty, sizeof empty)) return 0;
    const bool starting = !memcmp(live, empty, sizeof empty);
    char marker[272], path[FS_MAX_PATH];
    if (!return_path(path, backup, ".staging") || strlen(path) >= sizeof marker ||
        strlen(profile) >= sizeof ((SaveTreeReceipt *)0)->profile) return -1;
    strcpy(marker, path);
    static const char magic[8] = "BRSTG01";
    SaveTreeReceipt receipt = {0};
    const int marked = read_save_receipt(marker, profile, user, magic, &receipt);
    if (marked < 0 || (marked && memcmp(receipt.digest, expected, SAVE_DIGEST_SIZE))) return -1;
    if (!starting && !marked) return SAVE_RESTORE_CHANGED;
    if (!journal) return marked ? -1 : 0;
    ReturnPlan plan = {0};
    SaveContents stage = {0};
    int result = -1;
    plan.items = calloc(RETURN_ENTRY_LIMIT, sizeof *plan.items);
    if (!plan.items || !return_path(path, backup, "") || !return_list(&plan, path, strlen(backup), 0)) {
        if (plan.unsupported && !marked) result = 0;
        goto done;
    }
    const u64 limit = journal / 2;
    if (!marked && (plan.total <= journal || plan.largest > limit)) {
        result = 0;
        goto done;
    }
    if (!limit || plan.largest > limit) goto done;
    qsort(plan.items, plan.count, sizeof *plan.items, return_order);
    if (!return_fingerprints(&plan, backup, expected, &stage)) goto done;
    size_t index = 0;
    if (!starting && !return_prefix(fs, &stage, &index)) {
        result = SAVE_RESTORE_CHANGED;
        goto done;
    }
    if (!marked) {
        memcpy(receipt.magic, magic, sizeof magic);
        strcpy(receipt.profile, profile);
        receipt.account = (SaveAllocation){user->uid, user->application_id, user->save_data_id, user->save_data_index};
        memcpy(receipt.digest, expected, SAVE_DIGEST_SIZE);
        if (!write_save_receipt(marker, &receipt)) goto done;
    }
    if (!return_result(fsdevCommitDevice("sdmc"), "SD receipt") ||
        read_save_receipt(marker, profile, user, magic, &receipt) != 1 ||
        memcmp(receipt.digest, expected, SAVE_DIGEST_SIZE) || !account_save_current(user)) goto done;
    say("saves: verified empty guest save, donor %llu bytes, journal %llu bytes, staged %zu/%u\n",
        (unsigned long long)plan.total, (unsigned long long)journal, index, plan.count);
    if (starting && !return_result(fsFsCreateDirectory(fs, RETURN_STAGE), "begin")) goto done;
    while (index < plan.count) {
        u64 bytes = 0;
        const size_t start = index;
        while (index < plan.count && index - start < RETURN_BATCH_ENTRIES) {
            const ReturnEntry *item = plan.items + index;
            const u64 size = item->bytes < 0 ? 0 : (u64)item->bytes;
            if (size > limit - bytes) break;
            if (!return_add_entry(fs, backup, item)) goto done;
            bytes += size;
            index++;
        }
        size_t checked;
        if (index == start || !return_prefix(fs, &stage, &checked) || checked != index ||
            !account_save_current(user) || !return_result(fsFsCommit(fs), "batch commit")) goto done;
        say("saves: verified donor stage %zu/%u\n", index, plan.count);
    }
    if (return_publish(fs, &plan, user, expected)) result = 1;
done:
    if (result < 0) say("saves: staged return incomplete. Backup and recovery record retained.\n");
    for (unsigned i = 0; i < plan.count; ++i) free(plan.items[i].path);
    free(plan.items);
    free(stage.entries);
    return result;
}
#undef RETURN_STAGE
