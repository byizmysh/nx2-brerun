"""Run the production NUP preparation bridge against safe and failed preflights."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
stb = repo.parents[1] / "modules/kaihen-sd-loader/vendor/seedswap/seedswap/source/vendor"
test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include "layered/bridge.h"
#include "layered/upstream/extract.h"

static uint64_t chosen = 0x0400000000010000ULL, need = 8192, free_bytes = 32u << 20;
static bool free_unknown, started;
static std::vector<Nup::Part> started_parts;

extern "C" int stbi_zlib_decode_noheader_buffer(char*, int, const char*, int) { return -1; }
namespace Extract {
bool NupSize(const std::vector<Nup::Part>&, uint64_t& size, std::string&) {
    size = need;
    return true;
}
bool QueryFreeSpace(const std::string&, uint64_t& bytes) {
    bytes = free_bytes;
    return !free_unknown;
}
bool StartNup(const std::vector<Nup::Part>& parts, const std::string&, const std::string& into,
              uint64_t, std::string&) {
    assert(into == "prepared/ready");
    started = true;
    started_parts = parts;
    return true;
}
}

static void put(const char* path, const char* bytes, size_t count) {
    FILE* file = std::fopen(path, "wb");
    assert(file && std::fwrite(bytes, 1, count, file) == count && std::fclose(file) == 0);
}
static void u32(unsigned char* at, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) at[i] = static_cast<unsigned char>(value >> (i * 8));
}
static void u64(unsigned char* at, uint64_t value) {
    for (unsigned i = 0; i < 8; ++i) at[i] = static_cast<unsigned char>(value >> (i * 8));
}
static void fixture(unsigned char (&data)[0x80 + 0x70]) {
    std::memset(data, 0, sizeof data);
    std::memcpy(data, "NUP\1", 4);
    u64(data + 8, 0x80);
    u64(data + 16, 0x70);
    u32(data + 0x48, 1);
    std::memcpy(data + 0x80, "TOC\1", 4);
    u64(data + 0x80 + 0x30, chosen);
}
int main() {
    assert(mkdir("Games", 0777) == 0);
    assert(mkdir("prepared", 0777) == 0);
    unsigned char data[0x80 + 0x70];
    fixture(data);
    put("Games/game.nup", reinterpret_cast<const char*>(data), sizeof data);
    char error[256] = {};
    uint64_t bytes = 0;
    assert(iz_layered_plan_nup("Games/game.nup", "prepared/ready", chosen, &bytes, error, sizeof error));
    assert(bytes == need && !started);
    assert(!iz_layered_plan_nup("Games/game.nup", "prepared/ready", chosen + 1, &bytes, error, sizeof error));
    assert(bytes == 0 && std::strstr(error, "title ID") && !started);
    put("Games/bad.nup", "NUPFILE", 7);
    assert(!iz_layered_plan_nup("Games/bad.nup", "prepared/ready", chosen, &bytes, error, sizeof error));
    assert(symlink("game.nup", "Games/link.nup") == 0);
    assert(!iz_layered_plan_nup("Games/link.nup", "prepared/ready", chosen, &bytes, error, sizeof error));
    assert(unlink("Games/game.nup") == 0);
    assert(!iz_layered_plan_nup("Games/game.nup", "prepared/ready", chosen, &bytes, error, sizeof error));
    put("Games/game.nup", reinterpret_cast<const char*>(data), sizeof data);
    free_unknown = true;
    assert(!iz_layered_plan_nup("Games/game.nup", "prepared/ready", chosen, &bytes, error, sizeof error));
    free_unknown = false;
    free_bytes = 16u << 20;
    assert(!iz_layered_plan_nup("Games/game.nup", "prepared/ready", chosen, &bytes, error, sizeof error));
    free_bytes = 32u << 20;
    put("prepared/ready", "keep", 4);
    assert(!iz_layered_unpack_nup("Games/game.nup", "prepared/ready", chosen, error, sizeof error));
    assert(!started);
    assert(unlink("prepared/ready") == 0);
    assert(iz_layered_unpack_nup("Games/game.nup", "prepared/ready", chosen, error, sizeof error));
    assert(started && started_parts.size() == 1 && started_parts[0].size == sizeof data);
    assert(access("Games/game.nup", F_OK) == 0);

    assert(mkdir("Games/parts", 0777) == 0);
    put("Games/parts/00", reinterpret_cast<const char*>(data), 120);
    put("Games/parts/01", reinterpret_cast<const char*>(data + 120), sizeof data - 120);
    started = false;
    assert(iz_layered_plan_nup("Games/parts", "prepared/another", chosen, &bytes, error, sizeof error));
    assert(iz_layered_unpack_nup("Games/parts", "prepared/ready", chosen, error, sizeof error));
    assert(started && started_parts.size() == 2 && started_parts[0].size == 120 &&
           started_parts[1].size == sizeof data - 120);
    started = false;
    assert(!iz_layered_plan_nup("Games/parts", "Games/parts/new", chosen, &bytes, error, sizeof error));
    assert(!started && access("Games/parts/00", F_OK) == 0);
    assert(mkdir("prepared/size-gate", 0777) == 0);
    assert(mkdir("prepared/size-gate/exefs", 0777) == 0);
    put("prepared/size-gate/exefs/main", "program", 7);
    put("prepared/size-gate/romfs.bin", "1234567", 7);
    IzLayeredMetadata metadata{};
    const char* legacy_info = "title_id=0100000000001000\nkind=1\nborrow_romfs=0\ntitle=Example\n";
    put("prepared/size-gate/info.txt", legacy_info, std::strlen(legacy_info));
    assert(iz_layered_switch_folder("prepared/size-gate", nullptr, &metadata) && metadata.bytes == 7);
    const char* sized_info = "title_id=0100000000001000\nkind=1\nborrow_romfs=0\nromfs_size=7\ntitle=Example\n";
    put("prepared/size-gate/info.txt", sized_info, std::strlen(sized_info));
    assert(iz_layered_switch_folder("prepared/size-gate", nullptr, &metadata) && metadata.bytes == 7);
    const char* wrong_info = "title_id=0100000000001000\nkind=1\nborrow_romfs=0\nromfs_size=8\ntitle=Example\n";
    put("prepared/size-gate/info.txt", wrong_info, std::strlen(wrong_info));
    assert(!iz_layered_switch_folder("prepared/size-gate", nullptr, &metadata));
    put("prepared/size-gate/info.txt", sized_info, std::strlen(sized_info));
    assert(unlink("prepared/size-gate/romfs.bin") == 0);
    assert(mkdir("prepared/size-gate/romfs.bin", 0777) == 0);
    put("prepared/size-gate/romfs.bin/00", "12345", 5);
    put("prepared/size-gate/romfs.bin/01", "67", 2);
    assert(iz_layered_switch_folder("prepared/size-gate", nullptr, &metadata) && metadata.bytes == 7);
    assert(unlink("prepared/size-gate/romfs.bin/01") == 0);
    assert(!iz_layered_switch_folder("prepared/size-gate", nullptr, &metadata));
    assert(mkdir("prepared/borrow-gate", 0777) == 0);
    assert(mkdir("prepared/borrow-gate/exefs", 0777) == 0);
    put("prepared/borrow-gate/exefs/main", "program", 7);
    const char* borrowed_info = "title_id=0100000000001000\nkind=1\nborrow_romfs=1\nromfs_size=7\ntitle=Example\n";
    put("prepared/borrow-gate/info.txt", borrowed_info, std::strlen(borrowed_info));
    put("Games/shared.bin", "1234567", 7);
    assert(iz_layered_switch_folder("prepared/borrow-gate", "Games/shared.bin", &metadata) && metadata.bytes == 7);
    put("Games/shared.bin", "123456", 6);
    assert(!iz_layered_switch_folder("prepared/borrow-gate", "Games/shared.bin", &metadata));
    puts("NUP bridge: title, space, existing target, image size, missing split tail and shared image OK");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-nup-bridge-") as temp:
    root = Path(temp)
    (root / "test.cpp").write_text(test)
    executable = root / "test"
    subprocess.run([
        "g++", "-std=gnu++20", "-O2", "-ffunction-sections", "-fdata-sections", "-Isrc", "-I" + str(stb),
        str(root / "test.cpp"), "src/layered/bridge.cpp", "src/layered/direct_metadata.c",
        "src/layered/upstream/nup.cpp",
        "-Wl,--gc-sections", "-lcrypto", "-o", str(executable),
    ], check=True, cwd=repo)
    subprocess.run([str(executable)], check=True, cwd=root)
