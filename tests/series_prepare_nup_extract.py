"""Run the production NUP extractor against a small valid whole and split fixture."""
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


def fixture():
    main = bytearray(0x104)
    main[:4] = b"NSO0"
    struct.pack_into("<I", main, 0x10, 0x100)
    struct.pack_into("<I", main, 0x60, 4)
    struct.pack_into("<I", main, 0x100, 1)
    files = [(b"main", bytes(main)), (b"hello.txt", b"hello from NUP" + b"Q" * (32 << 20))]
    dirs = [(b"", [1, 2], []), (b"exefs", [], [0]), (b"romfs", [], [1])]
    names = bytearray()

    def name_ref(name):
        at = len(names)
        names.extend(name)
        return at, len(name)

    package_table = struct.pack("<QIIIIBB", TITLE, 0, 1, 2, 0, 0, 0).ljust(64, b"\0")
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
    for name, data in zip(file_names, (data for _, data in files)):
        offset = data_at + len(payload)
        struct.pack_into("<IIQQQ", toc, at, *name, len(data), offset, len(data))
        toc[at + 32:at + 64] = sha256(data).digest()
        payload += data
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
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include "layered/bridge.h"
#include "layered/upstream/extract.h"
extern "C" int stbi_zlib_decode_noheader_buffer(char*, int, const char*, int) { return -1; }
extern "C" int lfs_in_place(void) { return 0; }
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
    if (!std::strcmp(argv[3], "ready")) {
        IzLayeredMetadata metadata{};
        std::puts(iz_layered_folder(argv[2], &metadata) && metadata.title == title ? "ready" : "blocked");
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
    for source in ("src/switch_archive.c", "src/nup.c", "src/nup_parts.c", "src/nup_lz4b.c",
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
        "-Wl,--wrap=fsync", "-Wl,--wrap=renameat2", "-o", str(executable),
    ], check=True, cwd=repo)
    work = root / "card"
    (work / "Games").mkdir(parents=True)
    (work / "prepared").mkdir()
    payload = fixture()
    original = work / "Games/game.nup"
    original.write_bytes(payload)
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
    split = work / "Games/split"
    split.mkdir()
    (split / "00").write_bytes(payload[:145])
    (split / "01").write_bytes(payload[145:])
    for source, target in (("Games/game.nup", "prepared/whole"),
                           ("Games/split", "prepared/split")):
        subprocess.run([str(executable), source, target, "normal"], check=True, cwd=work)
        assert original.read_bytes() == payload
        folder = work / target
        assert (folder / "exefs/main").read_bytes()[:4] == b"NSO0"
        assert b"hello from NUP" in (folder / "romfs.bin").read_bytes()
        assert f"title_id={TITLE:016x}" in (folder / "info.txt").read_text()
        assert f"romfs_size={(folder / 'romfs.bin').stat().st_size}" in (folder / "info.txt").read_text()
        check = subprocess.run([str(executable), source, target, "ready"],
                               check=True, cwd=work, capture_output=True, text=True)
        assert check.stdout.strip() == "ready"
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
    print("Production StartNup/RunNup: whole, split, existing target, damaged payload, cancel, process cut, sync and commit failures OK")
