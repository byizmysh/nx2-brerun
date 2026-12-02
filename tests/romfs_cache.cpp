#include <cstdint>
#include "layered/prepared_romfs.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
static const char *phase = "";
extern "C" uint64_t iz_romfs_free(const char *) { return std::getenv("NO_ROOM") ? 0 : UINT64_MAX; }
extern "C" void iz_romfs_checkpoint(const char *event) {
    if (std::getenv("CUT") && !std::strcmp(event, std::getenv("CUT"))) _exit(86);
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
    if (!std::strcmp(argv[1], "stage") || !std::strcmp(argv[1], "restore") ||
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
