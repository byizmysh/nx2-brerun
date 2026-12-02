#include "../src/layered/home_resources.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
extern "C" bool iz_home_version_matches(uint64_t,const IzHomeRevision *) { return !std::getenv("BRERUN_NEW_REVISION"); }
extern "C" bool iz_home_installed(uint64_t,uint64_t) { return !std::getenv("BRERUN_NOT_INSTALLED"); }
extern "C" void iz_home_checkpoint(const char *step) {
    const char *cut=std::getenv("BRERUN_HOME_CUT"); if(cut && !std::strcmp(step,cut)) _exit(77);
}
int main(int argc,char **argv) {
    if(argc!=2) return 2;
    IzHomePack pack{}; char why[256]={0};
    const uint64_t title=UINT64_C(0x010013c00e930000);
    if (!std::strcmp(argv[1],"recover")) return iz_home_recover_game("data",title,why,sizeof why)?0:1;
    bool ok=iz_home_resource_review("data",title,"Tex",&pack,why,sizeof why);
    if (ok && !std::strcmp(argv[1],"versioned")) {
        pack.version_bound = true;
        pack.revision = {pack.program, 65536, true};
        ok=iz_home_resource_change("data",title,&pack,why,sizeof why);
    }
    if(ok && !std::strcmp(argv[1],"apply")) ok=iz_home_resource_change("data",title,&pack,why,sizeof why);
    std::printf("%d %u %s\n",pack.enabled,pack.files,why);
    return ok?0:1;
}
