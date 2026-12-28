// SPDX-License-Identifier: GPL-2.0-only
// One embedded launcher for all hbmenu shortcuts. The filename supplies only
// a catalog ID. Neither a command line nor a destination is read from disk.
#include <switch.h>
#include <string.h>
#include <sys/stat.h>
#include "install_layout.h"
#include "shortcut_catalog.h"

#define BRE_RUN KAIHEN_APP_ROOT "/" IZ_INSTALL_FOLDER ".nro"
int main(int argc, char **argv) {
    if (!argc || !argv[0] || !envHasNextLoad()) return 1;
    const char *name = strrchr(argv[0], '/');
    name = name ? name+1 : argv[0];
    if (strncmp(name, BR_HB_PREFIX, sizeof BR_HB_PREFIX-1)) return 1;
    const char *id = name + sizeof BR_HB_PREFIX-1;
    if (strspn(id,"0123456789abcdef") != 32 || strcmp(id+32,".nro")) return 1;
    struct stat st;
    if (stat(BRE_RUN,&st) || !S_ISREG(st.st_mode) || st.st_size < 128) return 1;
    char args[] = BRE_RUN " " IZ_SHORTCUT_ARGUMENT BR_HB_REQUEST "00000000000000000000000000000000";
    memcpy(args+sizeof args-33,id,32);
    return R_FAILED(envSetNextLoad(BRE_RUN,args));
}
