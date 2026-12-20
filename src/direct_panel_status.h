// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Inspect just the startup portion of the last per-game Direct log. No
// markers are shared between titles or written to a save directory.
static inline const char *br_panel_report(const char *log) {
    if (strstr(log,"[overlay] NO MEMORY for it") || strstr(log,"[overlay] no memory for the overlay") ||
        strstr(log,"[overlay] HUD allocation failed")) return "Last run: not enough panel memory";
    if (strstr(log,"[overlay] Driver cannot initialize") || strstr(log,"[overlay] the overlay's pool of memory couldn't"))
        return "Last run: panel initialization failed";
    if (strstr(log,"[overlay] Panel command recording failed")) return "Last run: panel recording failed";
    if (strstr(log,"[overlay] GPU fence busy")) return "Last run: panel waiting for GPU";
    if (strstr(log,"[overlay] First panel submitted")) return "Last run: panel submitted";
    if (strstr(log,"[overlay] No display textures")) return "Last run: no display textures";
    if (strstr(log,"[overlay] Unsupported display format")) return "Last run: unsupported display format";
    if (strstr(log,"[overlay] ready (") || strstr(log,"[overlay] HUD initialized"))
        return "Last run: panel initialized";
    return NULL;
}

static inline const char *br_last_panel(const char *dir) {
    char path[768];
    int n = snprintf(path,sizeof path,"%s/log.txt",dir);
    if (n<0 || (size_t)n>=sizeof path) return NULL;
    FILE *f=fopen(path,"rb");
    if (!f) return NULL;
    enum { LIMIT=128*1024 };
    const char *result=NULL;
    char *buf=malloc(LIMIT+1);
    if (buf) {
        size_t used=fread(buf,1,LIMIT,f);
        buf[used]=0;
        if (!ferror(f)) result=br_panel_report(buf);
        free(buf);
    }
    fclose(f);
    return result;
}
