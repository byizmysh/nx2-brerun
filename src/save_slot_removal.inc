// SPDX-License-Identifier: GPL-2.0-only
// Executed on the save reader. Resolve the game again on confirmation, never
// accept a browser path as the deletion target, and stay outside backups/.
static void slot_problem(SaveSlotRemoval *r, const char *reason) {
    r->phase = SLOT_FAILED;
    snprintf(r->problem, sizeof r->problem, "%s", reason);
}

static bool slot_parent_dirs(char *path) {
    struct stat status;
    if (strncmp(path, "sdmc:/", 6)) return false;
    for (char *p = path + 6, *end; (end = strchr(p, '/')); p = end + 1) {
        *end = 0;
        bool valid = *p && strcmp(p, ".") && strcmp(p, "..") && !strpbrk(p, ":\\") &&
                     !lstat(path, &status) && S_ISDIR(status.st_mode);
        *end = '/';
        if (!valid) return false;
    }
    return true;
}

static void run_slot_removal(const char *self, SaveSlotRemoval *r) {
    const bool check = r->phase == SLOT_CHECK;
    if (!check && r->phase != SLOT_DELETE) return;
    if (lfs_in_place() || lfs_language_pending() || iz_return_pending()) {
        slot_problem(r, "Finish donor recovery before deleting a save slot.");
        return;
    }
    char data[512], target[512], stage[512];
    if (!self || !r->title || !iz_game_data_path(self, r->title, data, sizeof data) ||
        !(r->direct ? iz_direct_slot_path(data, r->number, target, sizeof target) :
                      iz_game_slot_path(data, r->number, target, sizeof target)) ||
        strcmp(target, r->path) || !slot_parent_dirs(target)) {
        slot_problem(r, "Could not verify this game's save folder. Reopen Saved data.");
        return;
    }
    struct stat st;
    if (lstat(target, &st)) {
        slot_problem(r, errno == ENOENT ? "This slot is already empty." : "Could not read the slot. Check the SD card.");
        return;
    }
    if (!S_ISDIR(st.st_mode) || (!check && (r->inode != (uint64_t)st.st_ino || r->modified != st.st_mtime))) {
        slot_problem(r, "The slot changed. Reopen Saved data and review it again.");
        return;
    }
    IzSaveRestoreWork pending;
    if (!iz_save_restore_scan(data, r->number, &pending)) {
        slot_problem(r, "Could not check pending restores. Check the SD card and reopen Saved data.");
        return;
    }
    if (iz_save_snapshot_unconfirmed(target) || !iz_save_slot_committed(target) || pending.slot == r->number) {
        slot_problem(r, "Finish the pending save or restore before deleting this slot.");
        return;
    }
    if (check) {
        r->inode = (uint64_t)st.st_ino;
        r->modified = st.st_mtime;
        r->phase = SLOT_CONFIRM;
        return;
    }
    // Detach the complete tree before removing any files. An interrupted
    // recursive delete must never present a partial save to the next launch.
    const int n = snprintf(stage, sizeof stage, "%s/.deleting-%s-slot-%u", data,
                           r->direct ? "direct" : "layered", r->number);
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd || n < 0 || (size_t)n >= sizeof stage || !lstat(stage, &st) || errno != ENOENT ||
        lfs_in_place() || lfs_language_pending() || iz_return_pending() ||
        R_FAILED(fsFsRenameDirectory(sd, target + 5, stage + 5))) {
        slot_problem(r, "Could not move the slot for deletion. Check the SD card and any previous cleanup.");
        return;
    }
    if (R_FAILED(fsFsCommit(sd)) || R_FAILED(fsFsDeleteDirectoryRecursively(sd, stage + 5)) ||
        R_FAILED(fsFsCommit(sd))) {
        r->phase = SLOT_FAILED;
        snprintf(r->problem, sizeof r->problem, "Deletion incomplete. Check the SD card and %.108s before playing.",stage);
        return;
    }
    r->phase = SLOT_REMOVED;
}
