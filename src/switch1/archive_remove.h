// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "../switch_archive_internal.h"
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static bool package_path_safe(const char *path) {
    if (strncmp(path,"sdmc:/",6) || !path[6] || strpbrk(path+6,":\\\r\n") || strlen(path)>=512) return false;
    char copy[512];
    strcpy(copy,path);
    for (char *p=copy+6;;) {
        char *end=strchr(p,'/');
        if (end) *end=0;
        if (!*p || !strcmp(p,".") || !strcmp(p,"..")) return false;
        if (!end) return true;
        struct stat st;
        if (lstat(copy,&st) || !S_ISDIR(st.st_mode)) return false;
        *end='/';
        p=end+1;
    }
}

// Use only the exact suffixes captured by the archive reader. Remove the
// identifying part last so a failed removal leaves a recognizable package.
static bool remove_reviewed_parts(IzSwitchArchive *archive) {
    iz_archive_close(archive);
    for (unsigned i=iz_archive_part_count(archive);i--;) {
        char path[IZ_ARCHIVE_PATH_CAP];
        int len=snprintf(path,sizeof path,"%.*s%s",(int)archive->base_length,
                         archive->path,archive->suffixes[i]);
        if (len<=0 || len>=(int)sizeof path || unlink(path)) return false;
    }
    // A transfer can wrap parts in Update.nsz/Update.nsz.001. Leaving
    // that empty directory would make discovery report an incomplete patch.
    const char *slash=strrchr(archive->path,'/');
    if (slash && archive->path[archive->base_length]) {
        const char *parent=slash;
        while (parent>archive->path && parent[-1]!='/') --parent;
        const size_t len=archive->base_length-(size_t)(slash+1-archive->path);
        if (len==(size_t)(slash-parent) && !strncasecmp(parent,slash+1,len)) {
            char folder[IZ_ARCHIVE_PATH_CAP];
            memcpy(folder,archive->path,slash-archive->path);
            folder[slash-archive->path]=0;
            // Never recurse into folders that contain other files.
            (void)rmdir(folder);
        }
    }
    return true;
}
