#include "../src/layered/modimport.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
extern "C" void iz_modimport_checkpoint(const char *point) {
    if (std::getenv("BRERUN_IMPORT_CUT") && !std::strcmp(point,std::getenv("BRERUN_IMPORT_CUT"))) _exit(77);
}
int main(int argc, char **argv) {
    if (argc != 3) return 2;
    char why[256] = "";
    bool ok;
    if (!std::strcmp(argv[2], "recover")) ok = iz_modarchive_recover(argv[1],why,sizeof why);
    else {
        IzModArchive info{};
        ok = iz_modarchive_inspect(argv[1],"Tex.zip",&info,why,sizeof why);
        if (ok && !std::strcmp(argv[2],"install"))
            ok = iz_modarchive_install(argv[1],"Tex.zip",&info,nullptr,nullptr,why,sizeof why);
        if (ok && !std::strcmp(argv[2],"changed")) {
            ++info.catalog;
            ok = iz_modarchive_install(argv[1],"Tex.zip",&info,nullptr,nullptr,why,sizeof why);
        }
    }
    std::puts(why);
    return ok ? 0 : 1;
}
