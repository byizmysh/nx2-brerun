"""Run the production NUP extractor against a small valid whole and split fixture."""
import ctypes
from hashlib import sha256
from pathlib import Path
import os
import struct
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
stb = Path(os.environ.get("IZ2S_STB_INCLUDE", repo.parents[1] /
                          "modules/kaihen-sd-loader/vendor/seedswap/seedswap/source/vendor"))
TITLE = 0x0400000000010000


def zstd_frame(data):
    zstd = ctypes.CDLL("libzstd.so.1")
    zstd.ZSTD_compressBound.argtypes = [ctypes.c_size_t]
    zstd.ZSTD_compressBound.restype = ctypes.c_size_t
    zstd.ZSTD_compress.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p,
                                  ctypes.c_size_t, ctypes.c_int]
    zstd.ZSTD_compress.restype = ctypes.c_size_t
    out = ctypes.create_string_buffer(zstd.ZSTD_compressBound(len(data)))
    size = zstd.ZSTD_compress(out, len(out), data, len(data), 1)
    assert 0 < size <= len(out)
    return out.raw[:size]


def fixture(romfs_dirs=(), romfs_name=b"hello.txt", compress=False, short_stream=False, wrong_size=False, revision=0):
    main = bytearray(0x104)
    main[:4] = b"NSO0"
    struct.pack_into("<I", main, 0x10, 0x100)
    struct.pack_into("<I", main, 0x60, 4)
    struct.pack_into("<I", main, 0x100, 1)
    size = (3 << 20) if compress else (32 << 20)
    files = [(b"main", bytes(main)), (romfs_name, b"hello from NUP" + b"Q" * size)]
    dirs = [(b"", [1, 2], []), (b"exefs", [], [0]), (b"romfs", list(romfs_dirs), [1])]
    names = bytearray()

    def name_ref(name):
        at = len(names)
        names.extend(name)
        return at, len(name)

    package_table = struct.pack("<QIIIIBB", TITLE, 0, 1, 2, revision, 0, 0).ljust(64, b"\0")
    directory_table, children = bytearray(), []
    for name, child_dirs, child_files in dirs:
        entries = child_dirs + [len(dirs) + i for i in child_files]
        directory_table += struct.pack("<IIIIQ", *name_ref(name), len(children), len(entries), 0)
        children.extend(entries)
    file_names = [name_ref(name) for name, _ in files]
    names_at = 48 + len(package_table) + len(directory_table) + 80 * len(files) + 4 * len(children)
    toc_size = names_at + len(names)
    data_at = 128 + toc_size
    payload, toc = bytearray(), bytearray(toc_size)
    struct.pack_into("<4sIQQQQ", toc, 0, b"TOC\x01", 1, len(dirs), len(files), names_at, len(names))
    at = 48
    toc[at:at + len(package_table)] = package_table
    at += len(package_table)
    toc[at:at + len(directory_table)] = directory_table
    at += len(directory_table)
    for i, (name, (_, data)) in enumerate(zip(file_names, files)):
        packed = zstd_frame(data) if compress and i == 1 else data
        if short_stream and i == 1:
            packed = packed[:-1]
        offset = data_at + len(payload)
        struct.pack_into("<IIQQQ", toc, at, *name, len(data) - (wrong_size and i == 1), offset, len(packed))
        toc[at + 32:at + 64] = sha256(data).digest()
        toc[at + 64] = compress and i == 1
        payload += packed
        at += 80
    struct.pack_into(f"<{len(children)}I", toc, at, *children)
    toc[names_at:] = names
    head = bytearray(128)
    struct.pack_into("<4sIQQ", head, 0, b"NUP\x01", 0, 128, toc_size)
    head[24:56] = sha256(toc).digest()
    struct.pack_into("<QQI", head, 56, data_at, data_at + len(payload), 1)
    return head + toc + payload


switch = r'''
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <unistd.h>
#include <openssl/sha.h>
using s64 = int64_t;
using Result = int;
struct FsFileSystem {};
struct Aes128Context {};
struct Aes128CtrContext {};
struct Aes128XtsContext {};
struct Sha256Context { SHA256_CTX ctx; };
#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)
enum { FsCreateOption_BigFile = 1 };
static inline FsFileSystem* fsdevGetDeviceFileSystem(const char*) { return nullptr; }
static inline Result fsFsCreateFile(FsFileSystem*, const char*, s64, int) { return -1; }
static inline Result fsFsDeleteFile(FsFileSystem*, const char*) { return -1; }
static inline Result fsFsGetFreeSpace(FsFileSystem*, const char*, s64*) { return -1; }
static inline Result fsdevCommitDevice(const char*) {
    static int calls = 0;
    const char* fail = getenv("BRERUN_TEST_COMMIT_FAIL_AT");
    return fail && atoi(fail) == ++calls ? -1 : 0;
}
static inline uint64_t armGetSystemTick() { return static_cast<uint64_t>(getpid()); }
static inline void sha256ContextCreate(Sha256Context* s) { SHA256_Init(&s->ctx); }
static inline void sha256ContextUpdate(Sha256Context* s, const void* p, size_t n) { SHA256_Update(&s->ctx, p, n); }
static inline void sha256ContextGetHash(Sha256Context* s, void* p) { SHA256_Final((unsigned char*)p, &s->ctx); }
static inline void aes128ContextCreate(Aes128Context*, const void*, bool) {}
static inline void aes128DecryptBlock(Aes128Context*, void*, const void*) {}
static inline void aes128CtrContextCreate(Aes128CtrContext*, const void*, const void*) {}
static inline void aes128CtrCrypt(Aes128CtrContext*, void*, const void*, size_t) {}
static inline void aes128XtsContextCreate(Aes128XtsContext*, const void*, const void*, bool) {}
static inline void aes128XtsContextResetSector(Aes128XtsContext*, uint64_t, bool) {}
static inline void aes128XtsDecrypt(Aes128XtsContext*, void*, const void*, size_t) {}
'''

runner = r'''
#include <cassert>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cstring>
#include <fcntl.h>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include "layered/bridge.h"
#include "layered/upstream/extract.h"
extern "C" int stbi_zlib_decode_noheader_buffer(char*, int, const char*, int) { return -1; }
extern "C" int lfs_in_place(void) { return 0; }
static bool fail_thread;
extern "C" int __real_pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
extern "C" int __wrap_pthread_create(pthread_t* tid, const pthread_attr_t* attr, void* (*entry)(void*), void* arg) {
    return fail_thread ? EAGAIN : __real_pthread_create(tid, attr, entry, arg);
}
extern "C" int __real_open(const char*, int, ...);
extern "C" int __wrap_open(const char* path, int flags, ...) {
    if (!(flags & O_CREAT)) return __real_open(path, flags);
    const char* leaf = std::strrchr(path, '/');
    if (std::getenv("BRERUN_TEST_DAMAGE_MARKER_RO") && leaf && !std::strcmp(leaf + 1, ".brerun-romfs-damaged-v1")) {
        errno = EROFS;
        return -1;
    }
    va_list args;
    va_start(args, flags);
    const int mode = va_arg(args, int);
    va_end(args);
    return __real_open(path, flags, mode);
}
extern "C" int __real_fsync(int);
extern "C" int __wrap_fsync(int fd) {
    if (const char* fail = std::getenv("BRERUN_TEST_FSYNC_FAIL_FILE")) {
        char link[64], path[1024]{};
        std::snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
        const ssize_t count = readlink(link, path, sizeof path - 1);
        const char* leaf = count > 0 ? std::strrchr(path, '/') : nullptr;
        if (leaf && !std::strcmp(leaf + 1, fail)) { errno = EIO; return -1; }
    }
    return __real_fsync(fd);
}
extern "C" int __real_renameat2(int, const char*, int, const char*, unsigned);
extern "C" int __wrap_renameat2(int from_dir, const char* from, int to_dir, const char* to, unsigned flags) {
    static bool injected = false;
    const char* collide = std::getenv("BRERUN_TEST_COLLIDE");
    if (!injected && collide && !std::strcmp(to, collide)) {
        injected = true;
        if (std::strstr(to, "/.brerun-ready-v2")) {
            int fd = ::open(to, O_WRONLY | O_CREAT | O_EXCL, 0600);
            assert(fd >= 0 && ::write(fd, "FOREIGN", 7) == 7 && !::close(fd));
        } else {
            assert(!::mkdir(to, 0700));
            const std::string marker = std::string(to) + "/foreign";
            int fd = ::open(marker.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
            assert(fd >= 0 && ::write(fd, "FOREIGN", 7) == 7 && !::close(fd));
        }
    }
    return __real_renameat2(from_dir, from, to_dir, to, flags);
}
int main(int argc, char** argv) {
    assert(argc == 4);
    const uint64_t title = 0x0400000000010000ULL;
    char error[512] = {};
    uint64_t needed = 0;
    if (!std::strcmp(argv[3], "verify") || !std::strcmp(argv[3], "verify-fail") || !std::strcmp(argv[3], "duplicate")) {
        const bool good = std::strcmp(argv[3], "verify-fail") != 0;
        if (!std::strcmp(argv[3], "duplicate")) {
            IzLayeredMetadata metadata{};
            assert(iz_layered_folder(argv[2], &metadata));
            const std::string folder(argv[2]);
            const std::string root = folder.substr(0, folder.find_last_of('/'));
            assert(iz_layered_verify_nup_duplicate(argv[1], root.c_str(), title, metadata.nup_index));
        } else assert(iz_layered_verify_nup_romfs(argv[1], argv[2], title, error, sizeof error));
        for (unsigned i = 0; i < 5000; ++i) {
            IzLayeredProgress progress{};
            iz_layered_poll(&progress);
            if (progress.finished) {
                assert(!progress.cancelled && (good ? !*progress.error : std::strstr(progress.error, "differs") != nullptr));
                if (good) assert(progress.total && progress.done == progress.total);
                else assert(progress.romfs_mismatch);
                iz_layered_clear();
                if (std::getenv("BRERUN_TEST_DAMAGE_MARKER_RO")) {
                    IzLayeredMetadata metadata{};
                    assert(std::strstr(progress.error, "Could not record"));
                    assert(iz_layered_romfs_blocked(argv[2]));
                    assert(!iz_layered_prepared_nup(argv[1], argv[2], title, &metadata));
                }
                return 0;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        iz_layered_stop();
        return 4;
    }
    if (!std::strcmp(argv[3], "rebuild")) {
        assert(iz_layered_romfs_blocked(argv[2]) && iz_layered_nup_rebuildable(argv[1], argv[2], title));
        IzLayeredMetadata metadata{};
        assert(!iz_layered_prepared_nup(argv[1], argv[2], title, &metadata));
        assert(iz_layered_folder(argv[2], &metadata));
        const std::string folder(argv[2]), root = folder.substr(0, folder.find_last_of('/'));
        assert(!iz_layered_verify_nup_duplicate(argv[1], root.c_str(), title, metadata.nup_index));
        char retained[512]{};
        assert(iz_layered_retain_damaged_nup(argv[1], argv[2], title, retained, sizeof retained, error, sizeof error));
        assert(iz_layered_romfs_blocked(retained) && access(argv[2], F_OK) == -1 && access(argv[1], F_OK) == 0);
        std::puts(retained);
        return 0;
    }
    if (!std::strcmp(argv[3], "cancel-check")) {
        unsigned polls = 0;
        const auto stop = [](void* context) { return ++*static_cast<unsigned*>(context) >= 9; };
        assert(!iz_layered_check_nup(argv[1], argv[2], title, &needed, stop, &polls, error, sizeof error));
        assert(!needed && polls >= 9 && std::strstr(error, "cancelled") && access(argv[2], F_OK) == -1);
        return 0;
    }
    if (!std::strcmp(argv[3], "target")) {
        char target[256];
        assert(iz_layered_nup_target(argv[1], argv[2], title, target, sizeof target));
        std::puts(target);
        return 0;
    }
    if (!std::strcmp(argv[3], "ready")) {
        IzLayeredMetadata metadata{};
        std::puts(iz_layered_folder(argv[2], &metadata) && metadata.title == title ? "ready" : "blocked");
        return 0;
    }
    if (!std::strcmp(argv[3], "matched")) {
        IzLayeredMetadata metadata{};
        std::puts(iz_layered_prepared_nup(argv[1], argv[2], title, &metadata) ? "matched" : "blocked");
        return 0;
    }
    if (!std::strcmp(argv[3], "recoverable")) {
        std::puts(iz_layered_recoverable_nup(argv[1], argv[2], title) ? "yes" : "no");
        return 0;
    }
    if (!std::strcmp(argv[3], "retire-published")) {
        char retained[768]{};
        assert(iz_layered_retire_published_nup(argv[1], argv[2], title,
                                               retained, sizeof retained, error, sizeof error));
        std::puts(retained);
        return 0;
    }
    if (!std::strcmp(argv[3], "retire")) {
        char retained[768]{};
        assert(iz_layered_retire_nup_orphan(argv[1], argv[2], title,
                                           retained, sizeof retained, error, sizeof error));
        std::puts(retained);
        return 0;
    }
    if (!std::strcmp(argv[3], "orphan") || !std::strcmp(argv[3], "unverified")) {
        IzNupOrphan orphan{};
        assert(iz_layered_nup_orphan(argv[2], &orphan));
        assert(orphan.present && orphan.count == 1 && *orphan.path);
        assert(orphan.verified == (std::strcmp(argv[3], "unverified") != 0));
        if (orphan.verified) assert(orphan.bytes > 0);
        assert(!iz_layered_plan_nup(argv[1], argv[2], title, &needed, error, sizeof error));
        assert(std::strstr(error, orphan.path));
        return 0;
    }
    if (!iz_layered_plan_nup(argv[1], argv[2], title, &needed, error, sizeof error)) {
        std::fprintf(stderr, "plan: %s\n", error);
        return 2;
    }
    assert(needed > 0);
    if (!std::strcmp(argv[3], "retry-thread")) {
        fail_thread = true;
        assert(!iz_layered_unpack_nup(argv[1], argv[2], title, error, sizeof error));
        assert(std::strstr(error, "Could not start the preparation task"));
        assert(!Extract::Look().running && access(argv[2], F_OK) == -1);
        fail_thread = false;
    }
    if (!iz_layered_unpack_nup(argv[1], argv[2], title, error, sizeof error)) {
        std::fprintf(stderr, "start: %s\n", error);
        return 3;
    }
    bool action_done = false;
    for (unsigned i = 0; i < 5000; ++i) {
        IzLayeredProgress progress{};
        iz_layered_poll(&progress);
        if (!action_done && std::strstr(progress.stage, "The game's files")) {
            if (!std::strcmp(argv[3], "cut")) _Exit(77);
            if (!std::strcmp(argv[3], "cancel")) iz_layered_cancel();
            action_done = true;
        }
        if (progress.finished) {
            if (!std::strcmp(argv[3], "cancel") || !std::strcmp(argv[3], "fail") ||
                !std::strcmp(argv[3], "commit-fail") || !std::strcmp(argv[3], "sync-fail") ||
                !std::strcmp(argv[3], "collision")) {
                assert(*progress.error);
                if (!std::strcmp(argv[3], "cancel") || !std::strcmp(argv[3], "fail")) assert(action_done);
                if (!std::strcmp(argv[3], "sync-fail") || !std::strcmp(argv[3], "commit-fail") ||
                    !std::strcmp(argv[3], "collision"))
                    std::puts(progress.error);
            } else {
                assert(!*progress.error && progress.done <= progress.total);
            }
            iz_layered_clear();
            return 0;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    iz_layered_stop();
    return 4;
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-nup-extract-") as temp:
    root = Path(temp)
    (root / "switch.h").write_text(switch)
    (root / "runner.cpp").write_text(runner)
    executable = root / "runner"
    c_objects = []
    for source in ("src/switch_archive.c", "src/nup.c", "src/nup_parts.c", "src/nup_lz4b.c", "src/virtual_romfs.c",
                   "src/layered/direct_metadata.c"):
        obj = root / (Path(source).stem + ".o")
        subprocess.run([
            "cc", "-std=gnu11", "-O1", "-ffunction-sections", "-fdata-sections", "-Isrc",
            "-c", source, "-o", str(obj),
        ], check=True, cwd=repo)
        c_objects.append(str(obj))
    subprocess.run([
        "g++", "-std=gnu++20", "-O1", "-Wno-deprecated-declarations", "-ffunction-sections",
        "-fdata-sections", "-I" + str(root), "-Isrc", "-I" + str(stb),
        str(root / "runner.cpp"), "src/layered/bridge.cpp", "src/layered/prepared_exefs.cpp", "src/layered/upstream/extract.cpp",
        "src/layered/upstream/nup.cpp", *c_objects, "-Wl,--gc-sections", "-lzstd", "-lcrypto", "-pthread",
        "-Wl,--wrap=fsync", "-Wl,--wrap=open", "-Wl,--wrap=renameat2", "-Wl,--wrap=pthread_create", "-o", str(executable),
    ], check=True, cwd=repo)
    work = root / "card"
    (work / "Games").mkdir(parents=True)
    (work / "prepared").mkdir()
    payload = fixture()
    original = work / "Games/game.nup"
    original.write_bytes(payload)
    subprocess.run([executable, "Games/game.nup", "prepared/cancel-check", "cancel-check"],
                   cwd=work, check=True, timeout=15)
    # A checksum mismatch must fail during planning, before a destination exists.
    checksum_bad = bytearray(payload)
    checksum_bad[24] ^= 1
    damaged_index = work / "Games/index-checksum.nup"
    damaged_index.write_bytes(checksum_bad)
    rejected = subprocess.run([str(executable), "Games/index-checksum.nup", "prepared/rejected-index", "normal"],
                              cwd=work, capture_output=True, text=True)
    assert rejected.returncode == 2 and "checksum" in rejected.stderr, rejected.stderr
    assert not (work / "prepared/rejected-index").exists()
    assert damaged_index.read_bytes() == checksum_bad
    for name, bad in (("cycle", fixture(romfs_dirs=(2,))), ("empty-name", fixture(romfs_name=b"")),
                      ("truncated-part", payload[:-1])):
        (work / f"Games/{name}.nup").write_bytes(bad)
        planned = subprocess.run([executable, f"Games/{name}.nup", f"prepared/{name}", "normal"],
                                 cwd=work, capture_output=True, text=True, timeout=15)
        assert planned.returncode == 2 and "plan:" in planned.stderr
        assert not (work / f"prepared/{name}").exists()
    for name, encoded, mode in (("compressed", fixture(compress=True), "normal"),
                                ("truncated-zstd", fixture(compress=True, short_stream=True), "fail"),
                                ("wrong-size", fixture(compress=True, wrong_size=True), "fail")):
        (work / f"Games/{name}.nup").write_bytes(encoded)
        subprocess.run([executable, f"Games/{name}.nup", f"prepared/{name}", mode],
                       cwd=work, timeout=15, check=True)
        assert (work / f"prepared/{name}").exists() == (mode == "normal")
    assert not list((work / "prepared").glob(".unpacking-nup-*"))
    def target_for(source):
        return subprocess.run([executable, source, "prepared", "target"], cwd=work, check=True,
                              capture_output=True, text=True, timeout=15).stdout.strip()

    updated = work / "Games/update.nup"
    updated.write_bytes(fixture(revision=1))
    first_target = target_for("Games/game.nup")
    second_target = target_for("Games/update.nup")
    assert first_target != second_target
    subprocess.run([executable, "Games/game.nup", first_target, "normal"], cwd=work, check=True)
    wrong = subprocess.run([executable, "Games/game.nup", second_target, "normal"], cwd=work,
                           capture_output=True, text=True, timeout=15)
    assert wrong.returncode == 2 and "changed" in wrong.stderr and not (work / second_target).exists()
    subprocess.run([executable, "Games/update.nup", second_target, "normal"], cwd=work, check=True)
    assert (work / first_target / "romfs.bin").is_file() and (work / second_target / "romfs.bin").is_file()
    assert target_for("Games/game.nup") == first_target and target_for("Games/update.nup") == second_target
    matching = subprocess.run([executable, "Games/update.nup", second_target, "matched"],
                              cwd=work, capture_output=True, check=True, text=True, timeout=15)
    assert matching.stdout.strip() == "matched"
    subprocess.run([executable, "Games/game.nup", first_target, "verify"],
                   cwd=work, check=True, timeout=15)
    subprocess.run([executable, "Games/game.nup", first_target, "duplicate"],
                   cwd=work, check=True, timeout=15)
    verified_image = work / first_target / "romfs.bin"
    with verified_image.open("r+b") as image_file:
        image_file.seek(512 + 20)
        original_byte = image_file.read(1)
        image_file.seek(-1, os.SEEK_CUR)
        image_file.write(bytes([original_byte[0] ^ 1]))
    subprocess.run([executable, "Games/game.nup", first_target, "verify-fail"],
                   env={**os.environ, "BRERUN_TEST_DAMAGE_MARKER_RO": "1"}, cwd=work, check=True, timeout=15)
    assert not (work / first_target / ".brerun-romfs-damaged-v1").exists()
    subprocess.run([executable, "Games/game.nup", first_target, "verify-fail"],
                   cwd=work, check=True, timeout=15)
    retained = subprocess.run([executable, "Games/game.nup", first_target, "rebuild"],
                              cwd=work, capture_output=True, check=True, text=True, timeout=15).stdout.strip()
    assert (work / retained / "romfs.bin").is_file()
    subprocess.run([executable, "Games/game.nup", first_target, "normal"], cwd=work, check=True, timeout=15)
    assert original.read_bytes() == payload and (work / retained / "romfs.bin").is_file()
    physical = work / second_target / "romfs.bin"
    contents = physical.read_bytes()
    physical.unlink()
    physical.mkdir()
    (physical / "00").write_bytes(contents[:1000])
    (physical / "01").write_bytes(contents[1000:])
    subprocess.run([executable, "Games/update.nup", second_target, "verify"],
                   cwd=work, check=True, timeout=15)
    split = work / "Games/split"
    split.mkdir()
    (split / "00").write_bytes(payload[:145])
    (split / "01").write_bytes(payload[145:])
    for source, target in (("Games/game.nup", "prepared/whole"),
                           ("Games/split", "prepared/split")):
        mode = "retry-thread" if source == "Games/game.nup" else "normal"
        subprocess.run([str(executable), source, target, mode], check=True, cwd=work)
        assert original.read_bytes() == payload
        folder = work / target
        assert (folder / "exefs/main").read_bytes()[:4] == b"NSO0"
        assert b"hello from NUP" in (folder / "romfs.bin").read_bytes()
        assert f"title_id={TITLE:016x}" in (folder / "info.txt").read_text()
        assert f"romfs_size={(folder / 'romfs.bin').stat().st_size}" in (folder / "info.txt").read_text()
        check = subprocess.run([str(executable), source, target, "ready"],
                               check=True, cwd=work, capture_output=True, text=True)
        assert check.stdout.strip() == "ready"
        def match(input_path):
            return subprocess.run([str(executable), input_path, target, "matched"],
                                  check=True, cwd=work, capture_output=True, text=True).stdout.strip()

        assert match(source) == "matched"
        assert match("Games/split" if source == "Games/game.nup" else "Games/game.nup") == "blocked"
        # A newly replaced archive with the same title and path must not use a stale folder.
        if source == "Games/game.nup":
            original.write_bytes(checksum_bad)
            assert match(source) == "blocked"
            original.write_bytes(payload)
        assert match(source) == "matched"
    split_image = work / "prepared/split/romfs.bin"
    original_size = split_image.stat().st_size
    with split_image.open("ab") as image:
        image.write(b"X")
    assert subprocess.run([str(executable), "Games/game.nup", "prepared/split", "ready"],
                          check=True, cwd=work, capture_output=True, text=True).stdout.strip() == "blocked"
    with split_image.open("r+b") as image:
        image.truncate(original_size)
    assert subprocess.run([str(executable), "Games/game.nup", "prepared/split", "ready"],
                          check=True, cwd=work, capture_output=True, text=True).stdout.strip() == "ready"
    with split_image.open("r+b") as image:
        image.truncate(original_size - 1)
    assert subprocess.run([str(executable), "Games/game.nup", "prepared/split", "ready"],
                          check=True, cwd=work, capture_output=True, text=True).stdout.strip() == "blocked"
    folder = work / "prepared/whole"
    ready_record = folder / ".brerun-ready-v2"
    original_record = ready_record.read_bytes()
    assert original_record == b"NX2-BRERUN-PREPARED-V2\n"
    assert (folder / ".brerun-exefs-inventory-v1").read_bytes().startswith(b"NX2-BRERUN-EXEFS-V1\n")
    ready_record.unlink()
    assert subprocess.run([str(executable), "Games/game.nup", "prepared/whole", "ready"],
                          check=True, cwd=work, capture_output=True, text=True).stdout.strip() == "blocked"
    ready_record.write_bytes(original_record[:-1])
    assert subprocess.run([str(executable), "Games/game.nup", "prepared/whole", "ready"],
                          check=True, cwd=work, capture_output=True, text=True).stdout.strip() == "blocked"
    ready_record.write_bytes(original_record)
    assert subprocess.run([str(executable), "Games/game.nup", "prepared/whole", "ready"],
                          check=True, cwd=work, capture_output=True, text=True).stdout.strip() == "ready"
    intent_record = folder / ".brerun-prepare-v2"
    original_intent = intent_record.read_bytes()
    intent_record.write_bytes(original_intent[:-1])
    assert subprocess.run([str(executable), "Games/game.nup", "prepared/whole", "ready"],
                          check=True, cwd=work, capture_output=True, text=True).stdout.strip() == "blocked"
    intent_record.write_bytes(original_intent)
    intent_record.unlink()
    assert subprocess.run([str(executable), "Games/game.nup", "prepared/whole", "ready"],
                          check=True, cwd=work, capture_output=True, text=True).stdout.strip() == "blocked"
    ready_record.unlink()
    assert subprocess.run([str(executable), "Games/game.nup", "prepared/whole", "ready"],
                          check=True, cwd=work, capture_output=True, text=True).stdout.strip() == "ready"
    for fail_at, target, published, ready, reason in (
            (1, "intent-commit-fail", False, False, "preparation record"),
            (2, "nup-commit-fail", False, False, "NUP preparation record"),
            (3, "pre-commit-fail", False, False, "could not be confirmed"),
            (4, "post-commit-fail", True, False, "was published"),
            (5, "ready-commit-fail", True, True, "ready record")):
        env = dict(os.environ, BRERUN_TEST_COMMIT_FAIL_AT=str(fail_at))
        result = subprocess.run([str(executable), "Games/game.nup", "prepared/" + target, "commit-fail"],
                                check=True, cwd=work, env=env, capture_output=True, text=True)
        assert reason in result.stdout, result.stdout
        assert (work / "prepared" / target).exists() == published
        checked = subprocess.run([str(executable), "Games/game.nup", "prepared/" + target, "ready"],
                                 check=True, cwd=work, capture_output=True, text=True)
        assert checked.stdout.strip() == ("ready" if ready else "blocked")
        if published:
            assert (work / "prepared" / target / "exefs/main").read_bytes()[:4] == b"NSO0"
            assert f"title_id={TITLE:016x}" in (work / "prepared" / target / "info.txt").read_text()
        assert original.read_bytes() == payload
        assert not list((work / "prepared").glob(".unpacking-*"))
    managed = "sdmc:/nx2-brerun/games/0400000000010000"
    (work / "sdmc:/nx2-brerun/games").mkdir(parents=True)
    failed = subprocess.run([str(executable), "Games/game.nup", managed, "commit-fail"],
                            check=True, cwd=work,
                            env=dict(os.environ, BRERUN_TEST_COMMIT_FAIL_AT="4"),
                            capture_output=True, text=True)
    assert "was published" in failed.stdout
    assert (work / managed).exists()
    assert subprocess.run([str(executable), "Games/game.nup", managed, "recoverable"],
                          check=True, cwd=work, capture_output=True, text=True).stdout.strip() == "yes"
    receipt = work / managed / ".brerun-nup-intent"
    intact_receipt = receipt.read_bytes()
    receipt.write_bytes(intact_receipt[:-1] + bytes([intact_receipt[-1] ^ 1]))
    assert subprocess.run([str(executable), "Games/game.nup", managed, "recoverable"],
                          check=True, cwd=work, capture_output=True, text=True).stdout.strip() == "no"
    receipt.write_bytes(intact_receipt)
    retired = subprocess.run([str(executable), "Games/game.nup", managed, "retire-published"],
                             check=True, cwd=work, capture_output=True, text=True).stdout.strip()
    assert not (work / managed).exists() and (work / retired).exists()
    assert (work / retired / ".brerun-nup-intent").exists()
    subprocess.run([str(executable), "Games/game.nup", managed, "normal"], check=True, cwd=work)
    assert (work / managed / ".brerun-ready-v2").exists()
    assert original.read_bytes() == payload
    for fail_file, target, published, reason in (
            (".brerun-prepare-v2", "sync-intent-fail", False, "preparation record"),
            ("main", "sync-main-fail", False, "exefs/main"),
            ("info.txt", "sync-info-fail", False, "info.txt"),
            (".brerun-exefs-content-v1", "sync-content-fail", False, "ExeFS inventory"),
            (".brerun-ready-v2.pending", "sync-ready-fail", True, "ready record")):
        env = dict(os.environ, BRERUN_TEST_FSYNC_FAIL_FILE=fail_file)
        result = subprocess.run([str(executable), "Games/game.nup", "prepared/" + target, "sync-fail"],
                                check=True, cwd=work, env=env, capture_output=True, text=True)
        assert reason in result.stdout, result.stdout
        assert (work / "prepared" / target).exists() == published
        checked = subprocess.run([str(executable), "Games/game.nup", "prepared/" + target, "ready"],
                                 check=True, cwd=work, capture_output=True, text=True)
        assert checked.stdout.strip() == "blocked"
        assert original.read_bytes() == payload
        assert not list((work / "prepared").glob(".unpacking-*"))
    existing = work / "prepared/existing"
    existing.mkdir()
    (existing / "marker").write_text("keep")
    blocked = subprocess.run([str(executable), "Games/game.nup", "prepared/existing", "normal"],
                             cwd=work, capture_output=True, text=True)
    assert blocked.returncode == 2 and (existing / "marker").read_text() == "keep"
    collided = subprocess.run([str(executable), "Games/game.nup", "prepared/raced-folder", "collision"],
                            cwd=work, capture_output=True, text=True,
                            env=dict(os.environ, BRERUN_TEST_COLLIDE="prepared/raced-folder"), check=True)
    assert "could not be published" in collided.stdout, collided.stdout
    assert (work / "prepared/raced-folder/foreign").read_text() == "FOREIGN"
    assert not list((work / "prepared").glob(".unpacking-*"))
    collided = subprocess.run([str(executable), "Games/game.nup", "prepared/raced-ready", "collision"],
                            cwd=work, capture_output=True, text=True,
                            env=dict(os.environ, BRERUN_TEST_COLLIDE="prepared/raced-ready/.brerun-ready-v2"), check=True)
    assert "ready record could not be confirmed" in collided.stdout
    assert (work / "prepared/raced-ready/.brerun-ready-v2").read_bytes() == b"FOREIGN"
    assert (work / "prepared/raced-ready/.brerun-ready-v2.pending").exists()
    assert subprocess.run([str(executable), "Games/game.nup", "prepared/raced-ready", "ready"],
                          check=True, cwd=work, capture_output=True, text=True).stdout.strip() == "blocked"
    assert original.read_bytes() == payload
    corrupt = bytearray(payload)
    corrupt[-1] ^= 1
    (work / "Games/corrupt.nup").write_bytes(corrupt)
    subprocess.run([str(executable), "Games/corrupt.nup", "prepared/corrupt", "fail"], check=True, cwd=work)
    assert (work / "Games/corrupt.nup").read_bytes() == corrupt
    assert not (work / "prepared/corrupt").exists()
    subprocess.run([str(executable), "Games/game.nup", "prepared/cancel", "cancel"], check=True, cwd=work)
    assert original.read_bytes() == payload and not (work / "prepared/cancel").exists()
    assert not list((work / "prepared").glob(".unpacking-*"))
    legacy = work / "prepared/.unpacking-older-unknown"
    legacy.mkdir()
    (legacy / "foreign").write_text("leave this alone")
    cut = subprocess.run([str(executable), "Games/game.nup", "prepared/cut", "cut"], cwd=work)
    assert cut.returncode == 77 and original.read_bytes() == payload and not (work / "prepared/cut").exists()
    abandoned = list((work / "prepared").glob(".unpacking-nup-*"))
    assert len(abandoned) == 1
    before = sorted((p.relative_to(abandoned[0]).as_posix(), p.stat().st_size) for p in abandoned[0].rglob("*") if p.is_file())
    subprocess.run([str(executable), "Games/game.nup", "prepared/cut", "orphan"], check=True, cwd=work)
    subprocess.run([str(executable), "Games/game.nup", "prepared/retry", "normal"], check=True, cwd=work)
    after = sorted((p.relative_to(abandoned[0]).as_posix(), p.stat().st_size) for p in abandoned[0].rglob("*") if p.is_file())
    assert before == after and original.read_bytes() == payload and (work / "prepared/retry/info.txt").exists()
    assert (legacy / "foreign").read_text() == "leave this alone"
    marker = abandoned[0] / ".brerun-nup-intent"
    altered = bytearray(marker.read_bytes())
    altered[-1] ^= 1
    marker.write_bytes(altered)
    subprocess.run([str(executable), "Games/game.nup", "prepared/cut", "unverified"], check=True, cwd=work)
    cut_again = subprocess.run([str(executable), "Games/game.nup", "prepared/cut2", "cut"], cwd=work)
    assert cut_again.returncode == 77
    retire = subprocess.run([str(executable), "Games/game.nup", "prepared/cut2", "retire"],
                            check=True, cwd=work, capture_output=True, text=True)
    retained = work / retire.stdout.strip()
    assert retained.exists() and (retained / ".brerun-nup-intent").exists()
    assert abandoned[0].exists()  # unrelated unverified work remains untouched
    subprocess.run([str(executable), "Games/game.nup", "prepared/cut2", "normal"], check=True, cwd=work)
    assert original.read_bytes() == payload and (work / "prepared/cut2/info.txt").exists()
    print("NUP preparation: whole, split, source identity, malformed trees and streams, cancellation, interrupted writes and recovery passed.")
