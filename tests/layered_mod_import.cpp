#include "../src/layered/modimport.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
extern "C" void iz_modimport_checkpoint(const char *point) {
    if (std::getenv("BRERUN_IMPORT_CUT") && !std::strcmp(point,std::getenv("BRERUN_IMPORT_CUT"))) _exit(77);
}
int main(int argc, char **argv) {
    if (argc < 3 || argc > 5) return 2;
    char why[256] = "";
    bool ok;
    const uint64_t program = argc >= 4 ? std::strtoull(argv[3],nullptr,16) : 0;
    const char *archive = argc == 5 ? argv[4] : "Tex.zip";
    if (!std::strcmp(argv[2], "recover")) ok = iz_modarchive_recover(argv[1],why,sizeof why);
    else {
        IzModArchive info{};
        ok = iz_modarchive_inspect(argv[1],archive,program,&info,why,sizeof why);
        if (ok && !std::strcmp(argv[2],"install"))
            ok = iz_modarchive_install(argv[1],archive,program,&info,nullptr,nullptr,why,sizeof why);
        if (ok && !std::strcmp(argv[2],"game-changed"))
            ok = iz_modarchive_install(argv[1],archive,program ^ 0x1000,&info,nullptr,nullptr,why,sizeof why);
        if (ok && !std::strcmp(argv[2],"changed")) {
            ++info.catalog;
            ok = iz_modarchive_install(argv[1],archive,program,&info,nullptr,nullptr,why,sizeof why);
        }
    }
    std::puts(why);
    return ok ? 0 : 1;
}
