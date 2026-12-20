// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "direct_module_paths.h"

extern int compat_look(const char *, uint8_t [32], uint64_t *);
extern int br_install_modules(const char *);

static bool br_modules_valid(const char *dir) {
    struct stat st;
    if (lstat(dir,&st) || !S_ISDIR(st.st_mode)) return false;
    uint8_t ids[3][32];
    for (unsigned i=0; i<3; ++i) {
        char file[192];
        uint64_t size = 0;
        int n = snprintf(file,sizeof file,"%s/compat%u.nso.zst",dir,i);
        if (n<0 || (size_t)n>=sizeof file || lstat(file,&st) || !S_ISREG(st.st_mode) ||
            st.st_size<=0 || st.st_size>(512LL<<20) || compat_look(file,ids[i],&size) ||
            size<256 || size>(512ULL<<20)) return false;
        for (unsigned j=0; j<i; ++j)
            if (!memcmp(ids[i],ids[j],sizeof ids[i])) return false;
    }
    return true;
}

static bool br_modules_find(unsigned *index) {
    const bool iz2s = !strcmp(iz_install_root(),IZ2S_APP_ROOT);
    const unsigned order[] = {iz2s ? BR_IZ2S : BR_KAIHEN, iz2s ? BR_IZ2S_LOCAL : BR_KAIHEN_LOCAL,
                              iz2s ? BR_KAIHEN : BR_IZ2S, iz2s ? BR_KAIHEN_LOCAL : BR_IZ2S_LOCAL, BR_SHARED};
    for (size_t i=0; i<sizeof order/sizeof *order; ++i) {
        if (br_modules_valid(br_module_root(order[i]))) {
            *index = order[i];
            return true;
        }
    }
    return false;
}

// The verified loader has already created .runtime. A damaged or partial
// user directory stays untouched. Publish all three files in one rename.
static const char *br_modules_prepare(unsigned *index) {
    if (br_modules_find(index)) return NULL;
    const char *io = "Could not save the Direct libraries. Check free space and the microSD card.";
    const bool iz2s = !strcmp(iz_install_root(),IZ2S_APP_ROOT);
    unsigned dest = iz2s ? BR_IZ2S : BR_KAIHEN;
    struct stat st;
    if (!lstat(br_module_root(dest),&st)) dest = iz2s ? BR_IZ2S_LOCAL : BR_KAIHEN_LOCAL;
    const char *root = br_module_root(dest);
    if (!lstat(root,&st)) return "Both Direct library folders are incomplete. Check compat and .runtime/compat in BreRun.";
    if (errno!=ENOENT) return io;
    char stage[128];
    for (unsigned trial=0; ; ++trial) {
        if (trial==32) return io;
        snprintf(stage,sizeof stage,"%s-setup-%02u",root,trial);
        if (!mkdir(stage,0777)) break;
        if (errno!=EEXIST) return io;
    }
    int result = br_install_modules(stage);
    if (!result && br_modules_valid(stage) && lstat(root,&st) && errno==ENOENT && !rename(stage,root)) {
        if (!br_modules_valid(root)) return io;
        *index = dest;
        return NULL;
    }
    for (unsigned i=0; i<3; ++i) {
        char file[192];
        snprintf(file,sizeof file,"%s/compat%u.nso.zst.tmp",stage,i);
        unlink(file);
        file[strlen(file)-4]=0;
        unlink(file);
    }
    rmdir(stage);
    return result==1 ? "For first setup, hold R while opening a Switch 1 game. Open BreRun and try Direct again." : io;
}

static bool br_direct_modules(char *args, size_t room, unsigned index) {
    const size_t n = strlen(args);
    if (n>=room || !br_module_root(index)) return false;
    int m = snprintf(args+n,room-n," modules=%u",index);
    return m>0 && (size_t)m<room-n;
}
