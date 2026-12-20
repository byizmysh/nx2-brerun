// SPDX-License-Identifier: GPL-2.0-only
#include "direct_view.h"

// The metadata and all file names are immutable after nx2_rom_open.
// Only the four cached SD handles are shared by the game's reader threads.
static struct {
    IzDirectView *on;
    uint64_t size;
    FsFileSystem *sd;
    const char *path[4];
    FsFile files[4];
    unsigned next, lock;
} mods;

static bool direct_source(void *ctx, const char *path, uint64_t at, void *to, size_t length) {
    u64 got = 0;
    if (!path) return !rom_read(ctx, at, to, length, &got) && got == length;
    if (!mods.sd || strncmp(path, "sdmc:/", 6)) return false;
    while (__atomic_exchange_n(&mods.lock, 1, __ATOMIC_ACQUIRE)) svcSleepThread(100000);
    unsigned i = 0;
    while (i < 4 && mods.path[i] != path) ++i;
    if (i == 4) {
        i = mods.next++ % 4;
        if (mods.path[i]) fsFileClose(&mods.files[i]);
        mods.path[i] = fsFsOpenFile(mods.sd, path + 5, FsOpenMode_Read, &mods.files[i]) ? NULL : path;
    }
    while (mods.path[i] && length) {
        if (fsFileRead(&mods.files[i], at, to, length, FsReadOption_None, &got) || !got || got > length) {
            fsFileClose(&mods.files[i]);
            mods.path[i] = NULL;
            break;
        }
        at += got;
        to = (u8 *)to + got;
        length -= got;
    }
    __atomic_store_n(&mods.lock, 0, __ATOMIC_RELEASE);
    return !length;
}

static void mods_open(Image *im) {
    if (!im->ok || im->size <= 0) return;
    mods.sd = fsdevGetDeviceFileSystem("sdmc");
    char error[256] = {0};
    mods.on = iz_direct_view_open(iz_dir, im->size, direct_source, im, &mods.size, error, sizeof error);
    if (mods.on) nx2_log("[mods] active RomFS view, %u MiB\n", (u64)(mods.size >> 20));
    else if (*error) nx2_log("[mods] using unmodified RomFS: %s\n", error);
}

static u32 mods_read(Image *im, u64 offset, u8 *to, u64 size, u64 *got) {
    (void)im;
    *got = 0;
    if (!iz_direct_view_read(mods.on, offset, to, size)) return 0x2ee202;
    *got = size;
    return 0;
}
