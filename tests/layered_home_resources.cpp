#include "../src/layered/home_resources.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <unistd.h>
static bool program_matches(uint64_t program) {
    const char *expected = std::getenv("BRERUN_HOME_TEST_PROGRAM");
    return !expected || program == std::strtoull(expected, nullptr, 16);
}
extern "C" bool iz_home_version_matches(uint64_t,const IzHomeRevision *revision) {
    return !std::getenv("BRERUN_NEW_REVISION") && program_matches(revision->program);
}
extern "C" bool iz_home_installed(uint64_t,uint64_t program) {
    return !std::getenv("BRERUN_NOT_INSTALLED") && program_matches(program);
}
extern "C" struct dirent *__real_readdir(DIR *directory);
extern "C" struct dirent *__wrap_readdir(DIR *directory) {
    if (const char *expected = std::getenv("BRERUN_HOME_SCAN_EIO")) {
        char descriptor[64], path[1024];
        std::snprintf(descriptor, sizeof descriptor, "/proc/self/fd/%d", dirfd(directory));
        const ssize_t length = readlink(descriptor, path, sizeof path - 1);
        if (length > 0) {
            path[length] = 0;
            if (std::strstr(path, expected)) {
                errno = EIO;
                return nullptr;
            }
        }
    }
    return __real_readdir(directory);
}
extern "C" void iz_home_checkpoint(const char *step) {
    const char *cut=std::getenv("BRERUN_HOME_CUT"); if(cut && !std::strcmp(step,cut)) _exit(77);
}
int main(int argc,char **argv) {
    if(argc<2 || argc>4) return 2;
    const char *data = argc >= 3 ? argv[2] : "data";
    const char *name = argc == 4 ? argv[3] : "Tex";
    IzHomePack pack{}; char why[256]={0};
    const uint64_t title=UINT64_C(0x010013c00e930000);
    if (!std::strcmp(argv[1],"recover")) {
        const bool ok = iz_home_recover_game(data,title,why,sizeof why);
        if (!ok) std::puts(why);
        return ok ? 0 : 1;
    }
    const IzHomePackRow row{data,name,false,false};
    bool ok=iz_home_resource_review(&row,title,nullptr,&pack,why,sizeof why);
    if (ok && !std::strcmp(argv[1],"versioned")) {
        pack.version_bound = true;
        pack.revision = {pack.program, 65536, true};
        ok=iz_home_resource_change(data,title,&pack,why,sizeof why);
    }
    if(ok && !std::strcmp(argv[1],"apply")) ok=iz_home_resource_change(data,title,&pack,why,sizeof why);
    std::printf("%d %u %s\n",pack.enabled,pack.files,why);
    return ok?0:1;
}
