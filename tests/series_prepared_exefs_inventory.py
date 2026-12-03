"""Exercise the rollback-compatible prepared ExeFS receipt on the host."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
test = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include "layered/bridge.h"

static void put(const std::string& path, const std::string& data) {
    FILE* f = fopen(path.c_str(), "wb");
    assert(f && fwrite(data.data(), 1, data.size(), f) == data.size());
    assert(!fclose(f));
}
static bool check(const char* root) {
    char error[256]{};
    return iz_layered_inventory_verify(root, error, sizeof error);
}
static void make(const char* root, bool npdm) {
    assert(!mkdir(root, 0700));
    const std::string folder(root);
    assert(!mkdir((folder + "/exefs").c_str(), 0700));
    put(folder + "/exefs/main", "valid-program");
    if (npdm) put(folder + "/exefs/main.npdm", "META");
    put(folder + "/exefs/rtld.stub", "");
    put(folder + "/exefs/sdk.stub", "");
    for (int i = 0; i != 10; ++i)
        put(folder + "/exefs/subsdk" + std::to_string(i) + ".stub", "");
    put(folder + "/info.txt", "title_id=0100000000001000\nkind=1\nsave=1\n");
}
int main() {
    make("nup", false);
    char error[256]{};
    assert(iz_layered_inventory_publish("nup", error, sizeof error));
    assert(check("nup"));
    put("nup/exefs/main", "x");
    assert(!check("nup"));
    put("nup/exefs/main", "valid-program");
    assert(check("nup"));
    assert(!unlink("nup/exefs/subsdk9.stub"));
    assert(!check("nup"));
    put("nup/exefs/subsdk9.stub", "");
    assert(check("nup"));
    put("nup/exefs/foreign", "");
    assert(!check("nup"));
    assert(!unlink("nup/exefs/foreign"));
    assert(!unlink("nup/exefs/subsdk9.stub"));
    assert(!symlink("main", "nup/exefs/subsdk9.stub"));
    assert(!check("nup"));
    assert(!unlink("nup/exefs/subsdk9.stub"));
    put("nup/exefs/subsdk9.stub", "");
    assert(check("nup"));
    put("nup/info.txt", "title_id=0100000000001000\nkind=1\nsave=2\nexefs_inventory=1\n");
    assert(!check("nup"));
    put("nup/info.txt", "title_id=0100000000001000\nkind=1\nsave=1\nexefs_inventory=1\n");
    assert(check("nup"));
    assert(!unlink("nup/.brerun-exefs-inventory-v1"));
    assert(!check("nup"));

    make("nsz", true);
    assert(iz_layered_inventory_publish("nsz", error, sizeof error));
    assert(check("nsz"));
    assert(!unlink("nsz/exefs/main.npdm"));
    assert(!check("nsz"));

    make("legacy", false);
    assert(check("legacy"));
    put("legacy/exefs/main", "x");
    assert(check("legacy"));
    put("legacy/info.txt", "title_id=0100000000001000\nkind=1\nsave=1");
    assert(check("legacy"));
    put("legacy/info.txt", "title_id=0100000000001000\nexefs_inventory=1");
    assert(!check("legacy"));
    puts("prepared ExeFS inventory: NUP, NSZ, faults, and legacy passed");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-exefs-inventory-") as temp:
    root = Path(temp)
    (root / "test.cpp").write_text(test)
    executable = root / "test"
    subprocess.run([
        "g++", "-std=gnu++20", "-O2", "-ffunction-sections", "-fdata-sections", "-Isrc",
        str(root / "test.cpp"), "src/layered/prepared_exefs.cpp",
        "-Wl,--gc-sections", "-o", str(executable),
    ], check=True, cwd=repo)
    subprocess.run([str(executable)], check=True, cwd=root)
