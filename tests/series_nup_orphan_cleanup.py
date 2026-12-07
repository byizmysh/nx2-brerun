"""Exercise the production NUP orphan cleanup bridge on interrupted work."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
stb = repo.parents[1] / "modules/kaihen-sd-loader/vendor/seedswap/seedswap/source/vendor"
runner = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include "layered/bridge.h"
#include "layered/nup_work.h"
#include "layered/upstream/extract.h"

namespace fs = std::filesystem;
extern "C" int lfs_in_place(void) { return 0; }
namespace Extract { Progress Look() { return {}; } }

static constexpr uint64_t title = 0x0400000000010000ULL;
static const std::string source = "Games/a.nup", dest = "prepared/game";
static std::string work(const char *suffix) { return "prepared/" + IzNupWork::prefix(dest) + suffix; }
static void put(const std::string& path, const void* data, size_t size) {
    FILE* f = std::fopen(path.c_str(), "wb");
    assert(f && std::fwrite(data, 1, size, f) == size && std::fclose(f) == 0);
}
static void create(const std::string& path, const std::string& from = source, uint64_t id = title) {
    assert(fs::create_directory(path));
    assert(fs::create_directory(path + "/exefs"));
    put(path + "/exefs/main", "NSO0", 4);
    put(path + "/romfs.bin", "ROMFS", 5);
    IzNupWork::Receipt receipt{};
    assert(IzNupWork::make(dest, from, id, 100, receipt));
    put(path + "/" + IzNupWork::receipt_name, &receipt, sizeof receipt);
}
static std::string retained;
static bool retire(const std::string& from = source, uint64_t id = title) {
    char error[256]{};
    char path[768]{};
    const bool ok = iz_layered_retire_nup_orphan(from.c_str(), dest.c_str(), id,
                                                path, sizeof path, error, sizeof error);
    assert(ok == (error[0] == 0));
    retained = path;
    return ok;
}
int main() {
    fs::create_directory("Games");
    fs::create_directory("prepared");
    put(source, "NUP", 3);
    const std::string first = work("one"), second = work("two");
    create(first);
    IzNupOrphan status{};
    assert(iz_layered_nup_orphan(dest.c_str(), &status) && status.present && status.verified && status.count == 1);
    assert(!retire("Games/other.nup") && !retire(source, title + 1) && fs::exists(first));
    fs::create_directory(dest);
    assert(!retire() && fs::exists(first));
    fs::remove(dest);
    fs::create_symlink("/tmp", first + "/exefs/foreign");
    assert(!retire() && fs::exists(first));
    fs::remove(first + "/exefs/foreign");
    create(second);
    assert(iz_layered_nup_orphan(dest.c_str(), &status) && status.count == 2 && !status.verified);
    assert(!retire() && fs::exists(first) && fs::exists(second));
    fs::remove_all(second);
    assert(retire() && !fs::exists(first) && fs::exists(source));
    assert(fs::exists(retained + "/exefs/main") && retained.find(".brerun-nup-recovered-") != std::string::npos);
    const std::string old_retained = retained;
    assert(iz_layered_nup_orphan(dest.c_str(), &status) && !status.present);
    // A retry can create another work folder; the old one no longer blocks it.
    create(first);
    assert(!retire() && fs::exists(first)); // Never replace the earlier retained copy.
    fs::remove_all(old_retained);
    assert(retire() && !fs::exists(first));
    fs::remove_all(retained);
    create(first, "Games/different.nup");
    assert(!retire() && fs::exists(first));
    fs::remove_all(first);
    create(first);
    FILE* f = std::fopen((first + "/.brerun-nup-intent").c_str(), "r+b");
    assert(f && std::fputc('X', f) != EOF && std::fclose(f) == 0);
    assert(!retire() && fs::exists(first));
    fs::remove_all(first);
    fs::create_directory_symlink("/tmp", first);
    assert(!retire() && fs::is_symlink(first));
    puts("Production NUP orphan quarantine: retry, identity, ambiguity, symlink and receipt checks OK");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-nup-cleanup-") as temp:
    root = Path(temp)
    (root / "runner.cpp").write_text(runner)
    executable = root / "runner"
    subprocess.run([
        "g++", "-std=gnu++20", "-O2", "-ffunction-sections", "-fdata-sections",
        "-Isrc", "-I" + str(stb), str(root / "runner.cpp"), "src/layered/bridge.cpp",
        "-Wl,--gc-sections", "-lcrypto", "-o", str(executable),
    ], check=True, cwd=repo)
    subprocess.run([str(executable)], check=True, cwd=root)
