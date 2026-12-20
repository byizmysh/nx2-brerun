#include <cstdint>
#include "layered/prepared_romfs.h"
#include "layered/patch_catalog.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
static const char *phase = "";
extern "C" uint64_t iz_romfs_free(const char *) { return std::getenv("NO_ROOM") ? 0 : UINT64_MAX; }
extern "C" void iz_romfs_checkpoint(const char *event) {
    phase = event;
    if (std::getenv("CUT") && !std::strcmp(event, std::getenv("CUT"))) _exit(86);
}
extern "C" int __real_fsync(int fd);
extern "C" int __wrap_fsync(int fd) {
    const char *cut = std::getenv("CUT");
    if (cut && !std::strcmp(cut, "rollback-journal")) {
        char link[64], path[1024];
        std::snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
        const ssize_t count = readlink(link, path, sizeof path - 1);
        if (count > 0) {
            path[count] = 0;
            if (std::strstr(path, "/sdmc:/switch/nx2-brerun/.layered.tmp")) _exit(88);
        }
    }
    struct stat status{};
    if (std::getenv("FAIL_PUBLISH_SYNC") && !std::strcmp(phase, "published") &&
        !fstat(fd, &status) && S_ISDIR(status.st_mode)) {
        errno = EIO;
        return -1;
    }
    return __real_fsync(fd);
}
static void note(void *, const char *s) {
    phase = s;
    if (std::getenv("EDIT") && !std::strcmp(s, "Checking for source changes")) {
        FILE *f = std::fopen(std::getenv("EDIT"), "wb");
        if (f) {
            std::fputs("new", f);
            std::fclose(f);
        }
    }
}
static bool stop(void *) { return std::getenv("CANCEL") && !std::strcmp(phase, std::getenv("CANCEL")); }
extern "C" int iz_stock_harness(const char *, const char *, const char *);
int main(int argc, char **argv) {
    if (argc != 4) return 7;
    if (!std::strcmp(argv[1], "toggle-patch")) {
        char message[300];
        const char *name = std::getenv("PATCH_NAME");
        iz_patch_catalog_scan(argv[3], argv[2]);
        for (int i = 0; name && i < iz_patch_catalog_count(); ++i) {
            if (std::strcmp(name, iz_patch_catalog_name(i))) continue;
            if (iz_patch_catalog_toggle(argv[3], argv[2], i, message, sizeof message)) return 0;
            std::fprintf(stderr, "%s\n", message);
            break;
        }
        return 1;
    }
    if (!std::strcmp(argv[1], "stage") || !std::strcmp(argv[1], "restore") || !std::strcmp(argv[1], "probe") ||
        !std::strcmp(argv[1], "report") || !std::strcmp(argv[1], "receipt"))
        return iz_stock_harness(argv[1], argv[2], argv[3]);
    char text[1024] = {};
    IzRomfsPaths plan{};
    bool ok =
        !std::strcmp(argv[1], "build")
            ? iz_prepare_romfs(argv[2], std::getenv("BORROW"), argv[3], stop, note, nullptr, text, sizeof text)
            : iz_prepared_romfs_plan(&plan, 123, !std::getenv("UNCONFIRMED"), !std::getenv("OVERLAY"),
                                     std::getenv("CLEAN"), argv[2], std::getenv("BORROW"), argv[3]);
    if (ok && std::strcmp(argv[1], "build")) {
        const char *start = std::strstr(plan.text, "image = ");
        if (!start || !std::strstr(plan.text, "replace = 1") || std::strstr(plan.text, "dir = ") ||
            std::strstr(plan.text, "layer = "))
            return 2;
        start += 8;
        std::snprintf(text, sizeof text, "%.*s", int(std::strcspn(start, "\n")), start);
    }
    std::puts(text);
    return ok ? 0 : 1;
}

extern "C" size_t __real_fread(void *,size_t,size_t,FILE *);
extern "C" int __real_fseeko(FILE *,off_t,int);
static unsigned long long bytes_in, bytes_out, seeks_in;
static int traced(FILE *f) {
    if (!std::getenv("TRACE_ORDERED")) return 0;
    char link[64], path[1024];
    std::snprintf(link,sizeof link,"/proc/self/fd/%d",fileno(f));
    ssize_t n=readlink(link,path,sizeof path-1);
    if (n<=0) return 0;
    path[n]=0;
    if (std::strstr(path,"/ordered-input/romfs.")) return 1;
    return std::strstr(path,"/ordered-cache/") && std::strstr(path,"/romfs.bin") ? 2 : 0;
}
extern "C" size_t __wrap_fread(void *dst,size_t size,size_t n,FILE *f) {
    int file=traced(f);
    const char *fault=std::getenv("FAIL_ORDERED");
    if (file && fault && !std::strcmp(fault,file==1?"input":"output") && n*size>4096) {
        errno=EIO;
        return 0;
    }
    size_t read=__real_fread(dst,size,n,f);
    if (file==1) bytes_in+=size*read;
    if (file==2) bytes_out+=size*read;
    return read;
}
extern "C" int __wrap_fseeko(FILE *f,off_t offset,int origin) {
    if (traced(f)==1) ++seeks_in;
    return __real_fseeko(f,offset,origin);
}
static struct Trace {
    ~Trace() {
        if (std::getenv("TRACE_ORDERED"))
            std::fprintf(stderr,"romfs-read %llu %llu %llu\n",bytes_in,bytes_out,seeks_in);
    }
} trace;
