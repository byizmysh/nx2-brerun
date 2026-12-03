#include "../src/layered/modimport.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
extern "C" void iz_modimport_checkpoint(const char *point) {
    if (std::getenv("BRERUN_IMPORT_CUT") && !std::strcmp(point, std::getenv("BRERUN_IMPORT_CUT"))) _exit(77);
}
int main(int argc, char **argv) {
    if (argc != 4) return 2;
    char message[512] = "";
    bool ok;
    if (!std::strcmp(argv[3], "recover")) ok = iz_modarchive_recover(argv[1], message, sizeof message);
    else {
        IzModRemoval review{};
        const bool archive = !std::strcmp(argv[3], "zip");
        ok = iz_mod_remove_review(argv[1], argv[2], archive, &review, message, sizeof message);
        if (ok && !std::strcmp(argv[3], "changed")) ++review.catalog;
        if (ok && std::strcmp(argv[3], "review")) ok = iz_mod_remove(argv[1], &review, message, sizeof message);
        if (ok) std::printf("%u files, %llu bytes\n", review.files, (unsigned long long)review.bytes);
    }
    std::puts(message);
    return ok ? 0 : 1;
}
