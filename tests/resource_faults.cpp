#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <sys/statvfs.h>
#include <unistd.h>

extern "C" int __real_statvfs(const char *, struct statvfs *);
extern "C" int __wrap_statvfs(const char *path, struct statvfs *space) {
    const int result = __real_statvfs(path,space);
    if (!result && std::getenv("BRERUN_CARD_FULL")) space->f_bavail = 0;
    return result;
}
extern "C" int __real_statvfs64(const char *, struct statvfs64 *);
extern "C" int __wrap_statvfs64(const char *path, struct statvfs64 *space) {
    const int result = __real_statvfs64(path,space);
    if (!result && std::getenv("BRERUN_CARD_FULL")) space->f_bavail = 0;
    return result;
}
extern "C" ssize_t __real_write(int, const void *, size_t);
extern "C" ssize_t __wrap_write(int fd, const void *buf, size_t count) {
    if (const char *trace=std::getenv("TRACE_CACHE_WRITES")) {
        char link[64], path[1024];
        std::snprintf(link,sizeof link,"/proc/self/fd/%d",fd);
        const ssize_t n=readlink(link,path,sizeof path-1);
        if (n>0) {
            path[n]=0;
            if (std::strstr(path,"/pending/romfs.bin")) {
                static unsigned writes;
                ++writes;
                std::fputs("output-write\n",stderr);
                if (writes>=2) {
                    if (!std::strcmp(trace,"zero")) return 0;
                    if (!std::strcmp(trace,"full")) { errno=ENOSPC; return -1; }
                    if (!std::strcmp(trace,"interrupted") || (writes==2 && !std::strcmp(trace,"retry"))) {
                        errno=EINTR;
                        return -1;
                    }
                    if (!std::strcmp(trace,"partial-then-error")) {
                        if (writes>2) { errno=EIO; return -1; }
                        count=count>7 ? 7 : count;
                    }
                }
                if (!std::strcmp(trace,"short") && count>4095) count=4095;
            }
        }
    }
    const char *part = std::getenv("BRERUN_WRITE_FULL");
    if (part && *part) {
        char link[64], path[1024];
        std::snprintf(link,sizeof link,"/proc/self/fd/%d",fd);
        const ssize_t n=readlink(link,path,sizeof path-1);
        if(n>0) {
            path[n]=0;
            if(std::strstr(path,part)) { errno=ENOSPC; return -1; }
        }
    }
    return __real_write(fd, buf, count);
}

#ifdef IZ_ROMFS_TEST
#include <dirent.h>
extern "C" dirent *__real_readdir(DIR *);
extern "C" int __real_closedir(DIR *);
static DIR *mod_parent;
extern "C" dirent *__wrap_readdir(DIR *d) {
    for (;;) {
        dirent *row=__real_readdir(d);
        if (!row || std::strcmp(row->d_name,"line.txt")) return row;
        if (!std::getenv("OMIT_MOD_ENTRY")) {
            if (std::getenv("MOD_DIR_CLOSE")) mod_parent=d;
            return row;
        }
    }
}
extern "C" int __wrap_closedir(DIR *d) {
    const bool fail=mod_parent==d;
    if (fail) mod_parent=nullptr;
    int rc=__real_closedir(d);
    if (fail) { errno=EIO;return -1; }
    return rc;
}
#endif
