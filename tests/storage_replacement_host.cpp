#include "extract.h"
#include "storage_cleanup.h"
#include "storage_verify.h"
#include "switch1/romfs_inventory.h"
#include "usb_prepare.h"
#include "layered/prepared_state.h"
#include "layered/switch_work.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <mutex>
#include <openssl/sha.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
extern "C" {
void old_fixture(void);
void menu_cleanup(const char *);
void simulated_import(uint64_t);
int lfs_in_place(void);
}
using s64 = int64_t;
using Result = int;
using Sha256Context = SHA256_CTX;
static void sha256ContextUpdate(Sha256Context *ctx, const void *data, size_t size) {
    SHA256_Update(ctx, data, size);
}
struct FsFileSystem {};
#define R_FAILED(x) ((x) != 0)
#define R_SUCCEEDED(x) ((x) == 0)
enum { FsCreateOption_BigFile = 1 };
static FsFileSystem *fsdevGetDeviceFileSystem(const char *) { return nullptr; }
static int fsFsCreateFile(FsFileSystem *, const char *, s64, int) { return -1; }
static int fsFsDeleteFile(FsFileSystem *, const char *) { return -1; }
static int fsdevCommitDevice(const char *) {
    static int call;
    ++call;
    const char *fail = getenv("COMMIT_FAIL_AT");
    return fail && call == std::atoi(fail) ? -1 : 0;
}
static uint64_t armGetSystemTick() { return 1; }
static bool iz_switch_save_allocation_read(const char *, uint64_t *, uint64_t *) { return false; }
extern "C" bool iz_layered_split_image(const char *, uint64_t *) { return false; }
extern "C" bool iz_layered_inventory_publish(const char *, char *, size_t);
extern "C" bool iz_layered_incomplete_preparation(const char *path) {
    struct stat status{};
    const std::string intent = std::string(path) + "/" IZ_PREPARE_INTENT_NAME;
    const std::string ready = std::string(path) + "/" IZ_PREPARE_READY_NAME;
    return !lstat(intent.c_str(), &status) && lstat(ready.c_str(), &status) && errno == ENOENT;
}
namespace Extract {
#include "usb_source.h"
#include "prepared_copy.inc"

bool QueryFreeSpace(const std::string &, uint64_t &space) {
    space = std::strtoull(std::getenv("AVAILABLE"), nullptr, 10);
    return true;
}
} // namespace Extract
extern "C" void cancel_file_copy() { Extract::g_cancel = true; }
int main(int argc, char **argv) {
    if (argc != 2)
        return 2;
    const std::string cmd = argv[1];
    if (cmd == "fixture") {
        old_fixture();
        return 0;
    }
    if (cmd == "clean" || cmd == "back" || cmd == "undo") {
        menu_cleanup(argv[1]);
        return 0;
    }
    if (cmd == "import") {
        simulated_import(std::strtoull(std::getenv("AVAILABLE"), nullptr, 10));
        return 0;
    }
    if (cmd == "verify") {
        IzKitCheck check{};
        iz_storage_verify_kit("sdmc:/Games/new.nsz.nxbrerun/game",
                              "sdmc:/nx2-brerun/native-switch/0100000000002000-0011223344556677",
                              UINT64_C(0x0100000000002000), nullptr, nullptr, &check);
        std::printf("%d %s\n", check.verified, check.message);
        return 0;
    }
    const char *confirmed = getenv("CONFIRMED");
    Extract::RunSwitch("sdmc:/Games/new.nsz.nxbrerun/game",
                       "sdmc:/nx2-brerun/native-switch/0100000000002000-0011223344556677",
                       UINT64_C(0x0100000000002000), 7, "New",
                       cmd == "first" ? "" : "0100000000001000-0011223344556677",
                       UINT64_C(10000000), confirmed ? confirmed : "");
    std::printf("staging folder=%s error=%s recovery=%s\n", Extract::g_progress.folder.c_str(),
                Extract::g_progress.error.c_str(), Extract::g_progress.recovery.c_str());
    std::printf("final stage=%s\n", Extract::g_progress.stage.c_str());
}
