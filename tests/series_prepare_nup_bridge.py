"""Run the production NUP preparation bridge against safe and failed preflights."""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
stb = Path(os.environ.get("IZ2S_STB_INCLUDE", repo.parents[1] /
                          "modules/kaihen-sd-loader/vendor/seedswap/seedswap/source/vendor"))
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
#include "layered/nup_work.h"
#include "layered/prepared_state.h"
#include "layered/upstream/extract.h"

static uint64_t chosen = 0x0400000000010000ULL, need = 8192, free_bytes = 32u << 20;
static bool free_unknown, started;
static unsigned size_plans;
static std::vector<Nup::Part> started_parts;

extern "C" int stbi_zlib_decode_noheader_buffer(char*, int, const char*, int) { return -1; }
namespace Extract {
bool NupSize(const std::vector<Nup::Part>&, uint64_t& size, std::string&, IzNupCancel, void*) {
    ++size_plans;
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
static void edition_test() {
    unsigned char d[128 + 48 + 128]{};
    std::memcpy(d, "NUP\1", 4);
    u64(d + 8, 128); u64(d + 16, sizeof d - 128); u32(d + 72, 2);
    std::memcpy(d + 128, "TOC\1", 4); u32(d + 132, 2);
    for (unsigned flip = 0; flip < 3; ++flip) {
        u64(d + 176 + 64 * (flip % 2), chosen);
        u64(d + 176 + 64 * (1 - flip % 2), (chosen ^ (5ull << 56)) + (flip == 2 ? 0x2000 : 0));
        put("edition.nup", reinterpret_cast<const char*>(d), sizeof d);
        Nup::Info info{};
        std::string error;
        if (flip == 2) assert(!Nup::Read("edition.nup", info, error));
        else assert(Nup::Read("edition.nup", info, error) && info.title_id == chosen);
        assert(!unlink("edition.nup"));
    }
}
static void indexed_edition_test() {
    const unsigned offset=128+48+128;
    for (unsigned flip=0;flip<2;flip++) {
        unsigned char d[offset+8+0x4000]{};
        std::memcpy(d,"NUP\1",4); u64(d+8,128); u64(d+16,offset-128);
        u64(d+56,offset); u64(d+64,sizeof d); u32(d+72,2);
        std::memcpy(d+128,"TOC\1",4); u32(d+132,2);
        unsigned char *p1=d+176+64*flip;
        u64(d+176+64*(1-flip),chosen);
        u64(p1,chosen+1); u64(p1+32,offset); u32(p1+40,8+0x4000);
        u32(d+offset,1); u32(d+offset+4,0x4000);
        u64(d+offset+8+0x3078,chosen);
        for (unsigned pass=0;pass<2;pass++) {
            d[offset+8+0x3212]=pass;
            put("indexed.nup",reinterpret_cast<const char*>(d),sizeof d);
            Nup::Info info{};
            std::string error;
            const bool ok=Nup::Read("indexed.nup",info,error);
            assert(ok == (pass!=0) && (!ok || info.title_id==chosen+1));
            assert(!unlink("indexed.nup"));
        }
    }
}
int main() {
    edition_test();
    indexed_edition_test();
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
    const unsigned before = size_plans;
    assert(iz_layered_start_checked_nup("Games/parts", "prepared/ready", chosen, bytes,
                                        nullptr, nullptr, error, sizeof error));
    assert(size_plans == before);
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
    assert(!mkdir("sdmc:", 0777) && !mkdir("sdmc:/Games", 0777) && !mkdir("sdmc:/prepared", 0777));
    const char* folder = "sdmc:/prepared";
    const char* input = "sdmc:/Games/source.nup";
    put(input, reinterpret_cast<const char*>(data), sizeof data);
    char path[512]{};
    auto record = [&](const char* dest, const char* from, bool corrupt = false) {
        IzNupWork::Receipt receipt{};
        assert(IzNupWork::make(dest, from, chosen, 512, receipt));
        if (corrupt) ++receipt.digest[0];
        put("sdmc:/prepared/.brerun-nup-intent", reinterpret_cast<const char*>(&receipt), sizeof receipt);
    };
    assert(!iz_layered_source_nup(folder, chosen, path, sizeof path));
    record(folder, input);
    put("sdmc:/prepared/" IZ_PREPARE_INTENT_NAME, IZ_PREPARE_RECORD, sizeof(IZ_PREPARE_RECORD)-1);
    assert(!iz_layered_source_nup(folder, chosen, path, sizeof path)); // Interrupted publication.
    put("sdmc:/prepared/" IZ_PREPARE_READY_NAME, IZ_PREPARE_RECORD, sizeof(IZ_PREPARE_RECORD)-1);
    assert(iz_layered_source_nup(folder, chosen, path, sizeof path) && !strcmp(input, path));
    assert(!iz_layered_source_nup(folder, chosen + 1, path, sizeof path) && !path[0]);
    assert(!iz_layered_source_nup(folder, chosen, path, 4) && !path[0]);
    record(folder, input, true);
    assert(!iz_layered_source_nup(folder, chosen, path, sizeof path));
    record("sdmc:/other", input);
    assert(!iz_layered_source_nup(folder, chosen, path, sizeof path));
    record(folder, "sdmc:/Games/../Games/source.nup");
    assert(!iz_layered_source_nup(folder, chosen, path, sizeof path));
    record(folder, input);
    assert(!unlink(input));
    put("sdmc:/Games/other.nup", reinterpret_cast<const char*>(data), sizeof data);
    assert(!iz_layered_source_nup(folder, chosen, path, sizeof path)); // No substitute with the same title.
    assert(!symlink("other.nup", input));
    assert(!iz_layered_source_nup(folder, chosen, path, sizeof path));
    assert(!mkdir("sdmc:/Games/split", 0777));
    put("sdmc:/Games/split/00", reinterpret_cast<const char*>(data), 120);
    put("sdmc:/Games/split/01", reinterpret_cast<const char*>(data + 120), sizeof data - 120);
    record(folder, "sdmc:/Games/split");
    assert(iz_layered_source_nup(folder, chosen, path, sizeof path) && !strcmp(path, "sdmc:/Games/split/00"));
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
