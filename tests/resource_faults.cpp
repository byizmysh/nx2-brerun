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
