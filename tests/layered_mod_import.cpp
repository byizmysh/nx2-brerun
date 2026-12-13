#include "../src/layered/modimport.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
extern "C" void iz_modimport_checkpoint(const char *point) {
    if (std::getenv("BRERUN_IMPORT_CUT") && !std::strcmp(point,std::getenv("BRERUN_IMPORT_CUT"))) _exit(77);
}
static bool stop_import(void *context) {
    unsigned *calls = static_cast<unsigned *>(context);
    return ++*calls >= 4;
}
int main(int argc, char **argv) {
    if (argc < 3 || argc > 5) return 2;
    char why[256] = "";
    bool ok;
    const uint64_t program = argc >= 4 ? std::strtoull(argv[3],nullptr,16) : 0;
    const char *archive = argc == 5 ? argv[4] : "Tex.zip";
    if (!std::strcmp(argv[2], "recover")) ok = iz_modarchive_recover(argv[1],why,sizeof why);
    else if (!std::strcmp(argv[2], "delete-archive")) {
        IzModRemoval removal{};
        ok = iz_mod_remove_review(argv[1],archive,true,&removal,why,sizeof why) &&
             iz_mod_remove(argv[1],&removal,why,sizeof why);
    }
    else if (!std::strcmp(argv[2], "auto") || !std::strcmp(argv[2], "auto-stop") || !std::strcmp(argv[2], "upload")) {
        unsigned calls = 0;
        const int result = iz_modarchive_auto(argv[1],archive,program,!std::strcmp(argv[2],"upload"),
            !std::strcmp(argv[2],"auto-stop") ? stop_import : nullptr,nullptr,&calls,why,sizeof why);
        std::printf("result %d\n",result); ok = result >= 0;
    } else if (!std::strcmp(argv[2], "auto-all")) {
        ok = iz_modarchives_auto(argv[1],program,nullptr,nullptr,why,sizeof why);
        for (int i = 0; i < iz_modarchives_count(); ++i)
            std::printf("%s: %s\n",iz_modarchive_name(i),iz_modarchive_status(i));
    }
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
