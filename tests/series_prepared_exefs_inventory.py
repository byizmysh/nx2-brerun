"""Exercise the rollback-compatible prepared ExeFS receipt on the host."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include "layered/bridge.h"
#include "layered/prepared_state.h"

static void put(const std::string& path, const std::string& data) {
    FILE* f = fopen(path.c_str(), "wb");
    assert(f && fwrite(data.data(), 1, data.size(), f) == data.size());
    assert(!fclose(f));
}
static bool check(const char* root) {
    char error[256]{};
    return iz_layered_inventory_verify(root, error, sizeof error);
}
static std::string get(const char* path) {
    std::ifstream file(path, std::ios::binary);
    assert(file);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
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
    put("nup/exefs/main", "other-program");
    assert(!check("nup"));
    put("nup/exefs/main", "valid-program");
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
    const auto content = get("nup/" IZ_PREPARE_EXEFS_CONTENT_NAME);
    assert(!unlink("nup/" IZ_PREPARE_EXEFS_CONTENT_NAME));
    assert(!check("nup"));
    put("nup/" IZ_PREPARE_EXEFS_CONTENT_NAME, content + "x");
    assert(!check("nup"));
    put("nup/" IZ_PREPARE_EXEFS_CONTENT_NAME, content);
    const auto info = get("nup/info.txt");
    put("nup/info.txt", info + IZ_PREPARE_EXEFS_CONTENT_FIELD);
    assert(!check("nup"));
    auto tampered_info = info;
    tampered_info[tampered_info.find("save=1") + 5] = '2';
    put("nup/info.txt", tampered_info);
    assert(!check("nup"));
    put("nup/info.txt", info);
    assert(check("nup"));
    assert(!unlink("nup/.brerun-exefs-inventory-v1"));
    assert(!check("nup"));

    make("nsz", true);
    assert(iz_layered_inventory_publish("nsz", error, sizeof error));
    assert(check("nsz"));
    put("nsz/exefs/main.npdm", "MFTA");
    assert(!check("nsz"));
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

    make("v1", false);
    assert(iz_layered_inventory_publish("v1", error, sizeof error));
    const auto v1_info = std::string("title_id=0100000000001000\nkind=1\nsave=1\n") + IZ_PREPARE_EXEFS_INVENTORY_FIELD;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned char c : v1_info) hash = (hash ^ c) * UINT64_C(1099511628211);
    char field[17];
    snprintf(field, sizeof field, "%016llx", static_cast<unsigned long long>(hash));
    auto v1_receipt = get("v1/" IZ_PREPARE_EXEFS_INVENTORY_NAME);
    v1_receipt.replace(v1_receipt.find("info=") + 5, 16, field);
    put("v1/info.txt", v1_info);
    put("v1/" IZ_PREPARE_EXEFS_INVENTORY_NAME, v1_receipt);
    assert(!check("v1")); // A remaining content receipt must not be silently ignored.
    assert(!unlink("v1/" IZ_PREPARE_EXEFS_CONTENT_NAME));
    assert(check("v1"));
    put("v1/exefs/main", "x");
    assert(!check("v1"));
    puts("prepared ExeFS inventory: same-size module/NPDM changes, missing receipts, and legacy passed");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-exefs-inventory-") as temp:
    root = Path(temp)
    (root / "test.cpp").write_text(test)
    executable = root / "test"
    subprocess.run([
        "g++", "-std=gnu++20", "-O2", "-ffunction-sections", "-fdata-sections", "-Isrc",
        str(root / "test.cpp"), "src/layered/prepared_exefs.cpp",
        "-Wl,--gc-sections", "-lcrypto", "-o", str(executable),
    ], check=True, cwd=repo)
    subprocess.run([str(executable)], check=True, cwd=root)
