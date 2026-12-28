// SPDX-License-Identifier: GPL-2.0-or-later

// A container's game unpacked into a game folder (extract.h). The console's own: it needs zstd (a NUP's files) and the
// console's AES (an NSP's). The layouts are the ones nx2-layered's tools read on a PC: tools/nup.py (a NUP and the RomFS image
// made of loose files) and tools/nsp.py (an NSP opened with the console's keys).

#include "extract.h"
#include "../game_kind.h"
#include "nup_title.h"
#include "../bridge.h"
#include "../../storage_cleanup.h"
#include "../../switch1/romfs_inventory.h"
#include "../../nup_toc_layout.h"
#include "../../nup_edition.h"
#include "lfs_run.h"
#include "nup_lz4b.h"
#include "../nup_work.h"
#include "../archive_work.h"
#include "../switch_work.h"
#include "../prepared_state.h"
#include "switch_archive.h"
#include "usb_source.h"
#include "usb_prepare.h"
#include "romfs_header.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string_view>
#include <new>
#include <pthread.h>

#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#if defined(__linux__) && !defined(__SWITCH__)
#include <linux/fs.h>
#endif

#include <switch.h>

#include "../nup_data.hpp"

namespace Extract {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

u32 Rd32(const u8* p) {
    return static_cast<u32>(p[0]) | static_cast<u32>(p[1]) << 8 | static_cast<u32>(p[2]) << 16 | static_cast<u32>(p[3]) << 24;
}
u64 Rd64(const u8* p) {
    return static_cast<u64>(Rd32(p)) | static_cast<u64>(Rd32(p + 4)) << 32;
}
void Wr32(u8* p, u32 v) {
    for (int k = 0; k < 4; ++k) {
        p[k] = static_cast<u8>(v >> (8 * k));
    }
}
void Wr64(u8* p, u64 v) {
    Wr32(p, static_cast<u32>(v));
    Wr32(p + 4, static_cast<u32>(v >> 32));
}

// ---------------------------------------------------------------------------------------------
// What the thread is doing, for Look()

std::mutex g_mutex;
Progress g_progress;
std::atomic<u64> g_done{0};
std::atomic<bool> g_cancel{false};
std::mutex g_thread_mutex;
pthread_t g_thread;
bool g_thread_started;

// The requesting thread can press Back after the worker has already failed.
thread_local bool g_cancel_seen;
bool StopRequested() {
    if (!g_cancel.load(std::memory_order_relaxed)) return false;
    g_cancel_seen = true;
    return true;
}

void Stage(std::string_view text) {
    std::lock_guard lock{g_mutex};
    g_progress.stage = text;
}

constexpr std::size_t kBlock = 1 << 20;
const char* const kModules[] = {"rtld", "main", "subsdk0", "subsdk1", "subsdk2", "subsdk3", "subsdk4", "subsdk5", "subsdk6",
                                "subsdk7", "subsdk8", "subsdk9", "sdk"};

std::string Parent(const std::string& path) {
    return path.substr(0, path.rfind('/'));
}

bool IsUsbPath(const std::string& path) {
    return path.starts_with(IZ_USB_PREPARED_PREFIX);
}

bool CommitStorage(const std::string& path) {
#ifdef __SWITCH__
    if (IsUsbPath(path)) return iz_usb_preparation_commit();
#else
    (void)path;
#endif
    return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
}

// Checking a target with lstat before rename does not protect it from a
// concurrent FTP upload. The SD service refuses occupied destinations on
// Switch; use the corresponding no-replace operation in host fault tests.
bool PublishNew(const std::string& from, const std::string& to, bool directory) {
#ifdef __SWITCH__
    if (IsUsbPath(from) && IsUsbPath(to)) return std::rename(from.c_str(), to.c_str()) == 0;
    if (from.compare(0, 6, "sdmc:/") || to.compare(0, 6, "sdmc:/")) {
        errno = EINVAL;
        return false;
    }
    FsFileSystem* sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd) return false;
    const Result rc = directory ? fsFsRenameDirectory(sd, from.c_str() + 5, to.c_str() + 5) :
                                  fsFsRenameFile(sd, from.c_str() + 5, to.c_str() + 5);
    return R_SUCCEEDED(rc);
#elif defined(__linux__)
    (void)directory;
    return ::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0;
#else
    (void)from; (void)to; (void)directory;
    errno = ENOTSUP;
    return false;
#endif
}

bool RemoveTree(const std::string& path) {
    struct stat st;
    if (lstat(path.c_str(), &st) != 0) {
        return errno == ENOENT;
    }
    if (!S_ISDIR(st.st_mode)) {
        return std::remove(path.c_str()) == 0;
    }
    for (int guard = 0; guard < 1 << 20; ++guard) { // (one entry at a time: a folder isn't changed while it is read)
        DIR* d = opendir(path.c_str());
        if (!d) return false;
        std::string next;
        while (const dirent* e = readdir(d)) {
            if (std::strcmp(e->d_name, ".") != 0 && std::strcmp(e->d_name, "..") != 0) {
                next = path + "/" + e->d_name;
                break;
            }
        }
        closedir(d);
        if (next.empty()) {
            break;
        }
        if (!RemoveTree(next)) return false;
    }
    return rmdir(path.c_str()) == 0;
}

constexpr u64 kFat32FileLimit = UINT32_MAX;
constexpr u64 kRomfsPartSize = UINT64_C(4000) << 20;
/// A file being written, a block at a time.
class Out {
public:
    bool Open(const std::string& path) {
        f = std::fopen(path.c_str(), "wb");
        if (f) {
            std::setvbuf(f, nullptr, _IOFBF, 1 << 20);
        }
        return f != nullptr;
    }
    bool OpenImage(const std::string& path, u64 size) {
        image_size = size;
        usb = IsUsbPath(path);
        if (size <= kFat32FileLimit) return Create(path);
        if (size > INT64_MAX || (!IsUsbPath(path) && !path.starts_with("sdmc:/"))) return false;
        FsFileSystem* sd = IsUsbPath(path) ? nullptr : fsdevGetDeviceFileSystem("sdmc");
        if (sd) {
            Result rc = fsFsCreateFile(sd, path.c_str() + 5, static_cast<s64>(size), 0);
            if (R_FAILED(rc)) rc = fsFsCreateFile(sd, path.c_str() + 5, static_cast<s64>(size), FsCreateOption_BigFile);
            if (R_SUCCEEDED(rc)) {
                f = std::fopen(path.c_str(), "r+b");
                if (f) return true;
                // The driver created this image, but stdio cannot write it. Release
                // only the object that this call created before trying numbered parts.
                if (R_FAILED(fsFsDeleteFile(sd, path.c_str() + 5)) && rmdir(path.c_str())) return false;
            }
        }
        if ((size - 1) / kRomfsPartSize >= 64 || mkdir(path.c_str(), 0777)) return false;
        directory = path;
        return true;
    }
    bool Write(const void* data, std::size_t n) {
        if (image_size && n > image_size - written) return false;
        const auto* bytes = static_cast<const u8*>(data);
        while (n) {
            std::size_t step = n;
            if (!directory.empty()) {
                if (StopRequested()) return false;
                const u64 offset = written % kRomfsPartSize;
                if (!offset) {
                    if (f) {
                        if (usb) Stage(IZ_USB_STAGE_FLUSH);
                        if (!FinishPart()) return false;
                        if (usb) Stage(IZ_USB_STAGE_WRITE);
                    }
                    char name[4];
                    std::snprintf(name, sizeof name, "/%02u", static_cast<unsigned>(written / kRomfsPartSize));
                    if (!Create(directory + name)) return false;
                }
                step = static_cast<std::size_t>(std::min<u64>(step, kRomfsPartSize - offset));
            }
            if (!f || std::fwrite(bytes, 1, step, f) != step) return false;
            written += step;
            g_done += step;
            bytes += step;
            n -= step;
        }
        return true;
    }
    bool Zeros(u64 n) {
        static const u8 zero[0x1000] = {};
        while (n) {
            const std::size_t take = static_cast<std::size_t>(std::min<u64>(n, sizeof zero));
            if (!Write(zero, take)) {
                return false;
            }
            n -= take;
        }
        return true;
    }
    bool Close() {
        const bool complete = !image_size || written == image_size;
        if (!directory.empty()) return FinishPart() && complete;
        const bool closed = f && std::fclose(f) == 0;
        f = nullptr;
        return closed && complete;
    }
    bool Sync() {
        return f && !std::fflush(f) && !fsync(fileno(f));
    }
    ~Out() {
        if (f) {
            std::fclose(f);
        }
    }
    u64 written{};

private:
    bool Create(const std::string& path) {
        const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd < 0) return false;
        f = fdopen(fd, "wb");
        if (!f) { close(fd); return false; }
        std::setvbuf(f, nullptr, _IOFBF, 1 << 20);
        return true;
    }
    bool FinishPart() {
        const bool synced = Sync();
        const bool closed = f && std::fclose(f) == 0;
        f = nullptr;
        return synced && closed;
    }
    u64 image_size{};
    bool usb{};
    std::string directory;
    std::FILE* f{};
};

bool WriteSmall(const std::string& path, const void* data, std::size_t n) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        return false;
    }
    const bool written = std::fwrite(data, 1, n, f) == n;
    const bool synced = written && !std::fflush(f) && !fsync(fileno(f));
    const bool closed = std::fclose(f) == 0;
    return synced && closed;
}

// ---------------------------------------------------------------------------------------------
// A RomFS image of loose files (tools/nup.py's RomFS): the header, the files' bytes each at a multiple of 16, then the four
// tables (folders and files by hash, and their entries).

struct RomFile {
    std::string name;
    u64 size;
    u32 source; // What gives its bytes (the caller's number).
};

struct RomDir {
    std::string name;
    int parent{};
    u32 sibling{UINT32_MAX};
    std::vector<int> subs;
    std::vector<RomFile> files;
};

struct RomLayout {
    std::vector<u8> head;           // 0x200 bytes
    std::vector<u8> tail;           // after the files' bytes: the padding, then the tables
    struct Piece {
        u32 source;
        u64 offset, size;           // in the data
    };
    std::vector<Piece> order;
    u64 size{};                     // the whole image
};

u32 NameHash(u32 parent, const std::string& name) {
    u32 h = parent ^ 123456789u;
    for (const char ch : name) {
        h = (h >> 5) | (h << 27);
        h ^= static_cast<u8>(ch);
    }
    return h;
}

u32 Buckets(u32 n) {
    if (n < 3) {
        return 3;
    }
    if (n < 19) {
        return n | 1;
    }
    const auto divisible = [](u32 v) {
        for (u32 p : {2u, 3u, 5u, 7u, 11u, 13u, 17u}) {
            if (v % p == 0) {
                return true;
            }
        }
        return false;
    };
    while (divisible(n)) {
        ++n;
    }
    return n;
}

/// files: path ("a/b/c.bin") -> (size, source). False when a file and a folder have one name.
struct NupStop {
    IzNupCancel cancelled;
    void* context;
    bool operator()() const { return cancelled && cancelled(context); }
};

bool LayOut(const std::map<std::string, std::pair<u64, u32>>& files, RomLayout& out, std::string& error,
            const NupStop& stop) {
    struct Node {
        std::map<std::string, std::unique_ptr<Node>> dirs;
        std::map<std::string, std::pair<u64, u32>> files;
    };
    Node root;
    for (const auto& [path, entry] : files) {
        if (stop()) return false;
        Node* d = &root;
        std::size_t at = 0;
        for (;;) {
            const std::size_t slash = path.find('/', at);
            if (slash == std::string::npos) {
                const std::string name = path.substr(at);
                if (d->dirs.count(name)) {
                    error = path + ": a file and a folder have the same name there";
                    return false;
                }
                d->files[name] = entry;
                break;
            }
            const std::string name = path.substr(at, slash - at);
            if (d->files.count(name)) {
                error = path + ": a file and a folder have the same name there";
                return false;
            }
            auto& next = d->dirs[name];
            if (!next) {
                next = std::make_unique<Node>();
            }
            d = next.get();
            at = slash + 1;
        }
    }
    // the folders in the order met, breadth first, each one's in the order of their names
    std::vector<RomDir> dirs(1);
    std::vector<const Node*> nodes{&root};
    for (std::size_t k = 0; k < nodes.size(); ++k) {
        if (stop()) return false;
        const Node* n = nodes[k];
        for (const auto& [name, child] : n->dirs) {
            if (stop()) return false;
            RomDir d;
            d.name = name;
            d.parent = static_cast<int>(k);
            if (!dirs[k].subs.empty()) dirs[dirs[k].subs.back()].sibling = static_cast<u32>(dirs.size());
            dirs.push_back(std::move(d));
            dirs[k].subs.push_back(static_cast<int>(dirs.size()) - 1);
            nodes.push_back(child.get());
        }
        for (const auto& [name, entry] : n->files) {
            dirs[k].files.push_back({name, entry.first, entry.second});
        }
    }
    const auto pad4 = [](u64 n) { return (n + 3) & ~u64{3}; };
    std::vector<u32> dir_at(dirs.size());
    u32 at = 0;
    for (std::size_t k = 0; k < dirs.size(); ++k) {
        if (stop()) return false;
        dir_at[k] = at;
        at += static_cast<u32>(0x18 + pad4(dirs[k].name.size()));
    }
    const u32 dirs_size = at;
    std::vector<std::vector<u32>> file_at(dirs.size());
    std::vector<std::vector<u64>> file_off(dirs.size());
    at = 0;
    u64 data = 0;
    std::size_t nfiles = 0;
    for (std::size_t k = 0; k < dirs.size(); ++k) {
        for (const RomFile& f : dirs[k].files) {
            if (stop()) return false;
            data = (data + 15) & ~u64{15};
            file_at[k].push_back(at);
            file_off[k].push_back(data);
            out.order.push_back({f.source, data, f.size});
            at += static_cast<u32>(0x20 + pad4(f.name.size()));
            data += f.size;
            ++nfiles;
        }
    }
    const u32 files_size = at;
    constexpr u32 kNone = 0xFFFFFFFF;
    std::vector<u32> dir_hash(Buckets(static_cast<u32>(dirs.size())), kNone), file_hash(Buckets(static_cast<u32>(nfiles)), kNone);
    std::vector<u8> dir_table(dirs_size), file_table(files_size);
    for (std::size_t k = 0; k < dirs.size(); ++k) {
        if (stop()) return false;
        const RomDir& d = dirs[k];
        const u32 sibling = d.sibling == kNone ? kNone : dir_at[d.sibling];
        const u32 parent_at = dir_at[static_cast<std::size_t>(d.parent)];
        const u32 h = NameHash(parent_at, d.name) % static_cast<u32>(dir_hash.size());
        u8* e = dir_table.data() + dir_at[k];
        Wr32(e, parent_at);
        Wr32(e + 4, sibling);
        Wr32(e + 8, d.subs.empty() ? kNone : dir_at[static_cast<std::size_t>(d.subs[0])]);
        Wr32(e + 12, d.files.empty() ? kNone : file_at[k][0]);
        Wr32(e + 16, dir_hash[h]);
        Wr32(e + 20, static_cast<u32>(d.name.size()));
        std::memcpy(e + 0x18, d.name.data(), d.name.size());
        dir_hash[h] = dir_at[k];
        for (std::size_t j = 0; j < d.files.size(); ++j) {
            if (stop()) return false;
            const RomFile& f = d.files[j];
            const u32 fh = NameHash(dir_at[k], f.name) % static_cast<u32>(file_hash.size());
            u8* fe = file_table.data() + file_at[k][j];
            Wr32(fe, dir_at[k]);
            Wr32(fe + 4, j + 1 < d.files.size() ? file_at[k][j + 1] : kNone);
            Wr64(fe + 8, file_off[k][j]);
            Wr64(fe + 16, f.size);
            Wr32(fe + 24, file_hash[fh]);
            Wr32(fe + 28, static_cast<u32>(f.name.size()));
            std::memcpy(fe + 0x20, f.name.data(), f.name.size());
            file_hash[fh] = file_at[k][j];
        }
    }
    const u64 tables_at = (0x200 + data + 15) & ~u64{15};
    std::vector<u8> parts[4];
    parts[0].resize(dir_hash.size() * 4);
    for (std::size_t k = 0; k < dir_hash.size(); ++k) {
        Wr32(parts[0].data() + 4 * k, dir_hash[k]);
    }
    parts[1] = std::move(dir_table);
    parts[2].resize(file_hash.size() * 4);
    for (std::size_t k = 0; k < file_hash.size(); ++k) {
        Wr32(parts[2].data() + 4 * k, file_hash[k]);
    }
    parts[3] = std::move(file_table);
    out.head.assign(0x200, 0);
    Wr64(out.head.data(), 0x50);
    u64 where = tables_at;
    for (int k = 0; k < 4; ++k) {
        Wr64(out.head.data() + 8 + 16 * k, where);
        Wr64(out.head.data() + 16 + 16 * k, parts[k].size());
        where += parts[k].size();
    }
    Wr64(out.head.data() + 0x48, 0x200);
    out.tail.assign(tables_at - 0x200 - data, 0);
    for (auto& p : parts) {
        out.tail.insert(out.tail.end(), p.begin(), p.end());
    }
    out.size = where;
    return true;
}

// ---------------------------------------------------------------------------------------------
// A NUP container's files (tools/nup.py's Nup)

struct NupFile {
    u32 name_off, name_len;
    u64 size, at, kept;
    u8 digest[32];
    u8 codec;
};

struct NupPackage {
    u64 title;
    u32 root, exefs, romfs, version;
    int kind;
};

struct NupToc {
    std::vector<NupPackage> packages;
    std::vector<u8> toc;
    std::string index_digest;
    u64 ndirs{}, nfiles{}, data_at{}, declared{};
    std::size_t dirs_at{}, files_at{}, children_at{}, children_count{}, pool_at{}, pool_size{};

    std::string Name(u32 off, u32 len) const {
        if (len > 255 || off + static_cast<u64>(len) > pool_size) {
            return {};
        }
        return std::string{reinterpret_cast<const char*>(toc.data() + pool_at + off), len};
    }
    NupFile File(u64 k) const {
        const u8* p = toc.data() + files_at + 0x50 * k;
        NupFile f;
        f.name_off = Rd32(p);
        f.name_len = Rd32(p + 4);
        f.size = Rd64(p + 8);
        f.at = Rd64(p + 16);
        f.kept = Rd64(p + 24);
        std::memcpy(f.digest, p + 0x20, 32);
        f.codec = p[0x40];
        return f;
    }
    static bool NameValid(const std::string& name) {
        return name.find_first_not_of(". ") != std::string::npos &&
            name.find_first_of("/\\:") == std::string::npos &&
            std::none_of(name.begin(), name.end(), [](unsigned char ch) { return ch < 32 || ch == 127; });
    }
    /// Every file under a folder: its path from there, its number.
    bool Walk(u32 dir, std::vector<std::pair<std::string, u64>>& out, const NupStop& stop) const {
        std::vector<u8> visited(ndirs);
        std::size_t edges = children_count;
        return WalkTree(dir, "", out, visited, edges, 0, stop);
    }
    bool WalkTree(u32 dir, const std::string& prefix, std::vector<std::pair<std::string, u64>>& out,
                  std::vector<u8>& visited, std::size_t& edges, int depth, const NupStop& stop) const {
        if (dir >= ndirs || depth > 64 || visited[dir] || prefix.size() >= 0x300) {
            return false;
        }
        visited[dir] = 1;
        const u8* d = toc.data() + dirs_at + 0x18 * dir;
        const u32 first = Rd32(d + 8), count = Rd32(d + 12);
        if (static_cast<u64>(first) + count > children_count || count > edges) {
            return false;
        }
        edges -= count;
        for (u32 k = 0; k < count; ++k) {
            if (stop()) return false;
            const u32 node = Rd32(toc.data() + children_at + 4 * (first + k));
            if (node < ndirs) {
                const u8* sub = toc.data() + dirs_at + 0x18 * node;
                const std::string name = Name(Rd32(sub), Rd32(sub + 4));
                if (!NameValid(name) || !WalkTree(node, prefix + name + "/", out, visited, edges, depth + 1, stop)) {
                    return false;
                }
            } else if (node - ndirs < nfiles) {
                const NupFile f = File(node - ndirs);
                const std::string name = Name(f.name_off, f.name_len);
                const bool valid_payload = f.codec == 0 ? f.kept == f.size :
                    f.size && ((f.codec == 1 && f.kept) ||
                              (f.codec == NUP_LZ4B && f.kept >= NUP_LZ4B_MIN_EXTENT));
                const bool valid_offset = f.at >= data_at || (!f.at && !f.kept && !f.size);
                if (!NameValid(name) || prefix.size() + name.size() >= 0x300 ||
                    !valid_payload || !valid_offset || f.at > declared || f.kept > declared - f.at ||
                    f.size > INT64_MAX) return false;
                out.emplace_back(prefix + name, node - ndirs);
            } else {
                return false;
            }
        }
        return true;
    }
};

bool ReadToc(Nup::Reader& r, NupToc& t, std::string& error, const NupStop& stop) {
    if (stop()) return false;
    u8 head[0x80];
    if (!r.ReadAt(0, head, sizeof head) || std::memcmp(head, "NUP\x01", 4) != 0) {
        error = "it isn't a NUP container";
        return false;
    }
    const u64 toc_at = Rd64(head + 8), toc_size = Rd64(head + 16);
    const u64 data_at = Rd64(head + 56), declared = Rd64(head + 64);
    const u32 packages = Rd32(head + 72);
    if (toc_at < sizeof head || toc_size < 0x30 || toc_size > NUP_TOC_LIMIT ||
        toc_at > data_at || toc_size > data_at - toc_at || data_at > declared || declared > r.Size() ||
        !packages || packages > NUP_PACKAGE_LIMIT) {
        error = "its table of contents isn't one this reads";
        return false;
    }
    t.toc.resize(toc_size);
    Sha256Context sha;
    sha256ContextCreate(&sha);
    for (size_t at = 0; at < t.toc.size();) {
        if (stop()) return false;
        const size_t size = std::min(kBlock, t.toc.size() - at);
        if (!r.ReadAt(toc_at + at, t.toc.data() + at, size)) {
            error = "Its table of contents can't be read.";
            return false;
        }
        sha256ContextUpdate(&sha, t.toc.data() + at, size);
        at += size;
    }
    if (std::memcmp(t.toc.data(), "TOC\x01", 4) != 0) {
        error = "its table of contents can't be read";
        return false;
    }
    u8 digest[32];
    sha256ContextGetHash(&sha, digest);
    if (std::memcmp(digest, head + 24, sizeof digest)) {
        error = "its table of contents checksum does not match";
        return false;
    }
    t.index_digest = Nup::DigestHex(digest);
    const u8* p = t.toc.data();
    const u32 n = Rd32(p + 4);
    t.ndirs = Rd64(p + 8);
    t.nfiles = Rd64(p + 16);
    t.pool_at = static_cast<std::size_t>(Rd64(p + 24));
    t.pool_size = static_cast<std::size_t>(Rd64(p + 32));
    IzNupTocLayout layout{};
    if (n != packages || !iz_nup_toc_layout(t.toc.size(), n, t.ndirs, t.nfiles,
                                          t.pool_at, t.pool_size, &layout)) {
        error = "its table of contents isn't one this reads";
        return false;
    }
    t.dirs_at = layout.dirs_at;
    t.files_at = layout.files_at;
    t.children_at = layout.children_at;
    t.children_count = layout.children_count;
    t.data_at = data_at;
    t.declared = declared;
    t.packages.clear();
    for (u32 k = 0; k < n; ++k) {
        const u8* q = p + 0x30 + 0x40 * k;
        if (Rd32(q + 8) >= t.ndirs ||
            (Rd32(q + 12) != UINT32_MAX && Rd32(q + 12) >= t.ndirs) ||
            (Rd32(q + 16) != UINT32_MAX && Rd32(q + 16) >= t.ndirs)) {
            error = "a package refers to an invalid directory";
            return false;
        }
        t.packages.push_back({Rd64(q), Rd32(q + 8), Rd32(q + 12), Rd32(q + 16), Rd32(q + 20), q[0x18]});
    }
    return true;
}

template <typename Output>
bool CopyNupFile(Nup::Reader& r, const NupFile& f, Output& out, std::string& error, const std::string& name) {
    static BrNupBuffers buffers;
    return br_copy_nup_entry(r, f, out, error, name, buffers, [] { return StopRequested(); });
}

// ---------------------------------------------------------------------------------------------
// What a game is: its title id and kind, from its program (tools/game2.py's is_switch2 and tools/layered.py's kind)

long long MainFirstWord(const std::string& folder, bool* has_main = nullptr) {
    long long word = -1;
    if (std::FILE* file = std::fopen((folder + "/exefs/main").c_str(), "rb")) {
        struct stat st{};
        if (!fstat(fileno(file), &st) && S_ISREG(st.st_mode) && st.st_size > 0) {
            if (has_main) *has_main = true;
            word = iz_switch_main_word(file, st.st_size);
        }
        std::fclose(file);
    }
    return word;
}

u64 NpdmProgramId(const std::vector<u8>& npdm) {
    if (npdm.size() < 0x80 || std::memcmp(npdm.data(), "META", 4) != 0) {
        return 0;
    }
    const u32 at = Rd32(npdm.data() + 0x70);
    if (at + 0x18ull > npdm.size() || std::memcmp(npdm.data() + at, "ACI0", 4) != 0) {
        return 0;
    }
    return Rd64(npdm.data() + at + 0x10);
}

std::vector<u8> ReadAll(const std::string& path, long limit = (256l << 20) - 1) {
    std::vector<u8> out;
    if (std::FILE* f = std::fopen(path.c_str(), "rb")) {
        std::fseek(f, 0, SEEK_END);
        const long n = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (n > 0 && n <= limit) {
            out.resize(static_cast<std::size_t>(n));
            if (std::fread(out.data(), 1, out.size(), f) != out.size()) {
                out.clear();
            }
        }
        std::fclose(f);
    }
    return out;
}

struct Facts {
    u64 title_id{};
    std::string title, publisher, version, nup_index;
    std::vector<u8> icon, nacp;
};

/// info.txt, and the game's icon and control data, beside its exefs/ and romfs.bin.
bool WriteInfo(const std::string& folder, const Facts& facts, std::string& error,
               bool known_switch1 = false, u64 image_size = 0) {
    bool has_main = false;
    const long long word = MainFirstWord(folder, &has_main);
    const std::vector<u8> npdm = ReadAll(folder + "/exefs/main.npdm");
    if (!has_main) {
        error = "the game's program has no main module";
        return false;
    }
    // (a 32-bit game, kind 4, runs only in place of a 32-bit title with the same address space: its main.npdm's flags)
    const bool npdm_ok = npdm.size() > 0x0C && std::memcmp(npdm.data(), "META", 4) == 0;
    const bool bits32 = npdm_ok && !(npdm[0x0C] & 1);
    const int aspace = npdm_ok ? (npdm[0x0C] >> 1) & 7 : -1;
    const u64 program = nx2_npdm_program_id(npdm.data(), npdm.size());
    const u64 title = facts.title_id ? facts.title_id : program;
    const int kind = iz_game_kind(bits32, title, program, known_switch1, word == 1);
    u64 save = 0, journal = 0;
    if (facts.nacp.size() >= 0x3090) {
        save = Rd64(facts.nacp.data() + 0x3080);
        journal = Rd64(facts.nacp.data() + 0x3088);
    }
    std::FILE* f = std::fopen((folder + "/info.txt").c_str(), "wb");
    if (!f) {
        error = "info.txt couldn't be written";
        return false;
    }
    const auto flat = [](std::string s) {
        for (char& c : s) {
            if (c == '\n' || c == '\r') {
                c = ' ';
            }
        }
        return s;
    };
    std::fprintf(f, "# Game prepared by NX2 BreRun for kaiHEN LayeredFS\ntitle_id=%016llx\nkind=%d\ntitle=%s\npublisher=%s\nversion=%s\n"
                    "save=%llu\njournal=%llu\n",
                 static_cast<unsigned long long>(title), kind, flat(facts.title).c_str(), flat(facts.publisher).c_str(),
                 flat(facts.version).c_str(), static_cast<unsigned long long>(save), static_cast<unsigned long long>(journal));
    if (image_size) std::fprintf(f, "romfs_size=%llu\n", static_cast<unsigned long long>(image_size));
    if (!facts.nup_index.empty()) std::fprintf(f, "nup_index=%s\n", facts.nup_index.c_str());
    if (bits32) {
        std::fprintf(f, "aspace=%d\n", aspace);
    }
    const bool written = !std::ferror(f) && !std::fflush(f) && !fsync(fileno(f));
    const bool closed = std::fclose(f) == 0;
    const bool ok = written && closed;
    if (!ok) {
        error = "info.txt couldn't be written";
        return false;
    }
    if (!facts.icon.empty() && !WriteSmall(folder + "/icon.jpg", facts.icon.data(), facts.icon.size())) {
        error = "icon.jpg couldn't be written";
        return false;
    }
    if (!facts.nacp.empty() && !WriteSmall(folder + "/control.nacp", facts.nacp.data(), facts.nacp.size())) {
        error = "control.nacp couldn't be written";
        return false;
    }
    return true;
}

/// An empty <name>.stub for each module name the game hasn't: the title it runs in place of keeps none of its own.
bool WriteStubs(const std::string& exefs) {
    for (const char* m : kModules) {
        struct stat st;
        if (stat((exefs + "/" + m).c_str(), &st) != 0 && !WriteSmall(exefs + "/" + m + ".stub", "", 0)) {
            return false;
        }
    }
    return true;
}

bool ReadExact(const std::string& path, u64 length, Out* out, std::vector<u8>& buffer,
               Sha256Context* hash = nullptr) {
    std::FILE* in = std::fopen(path.c_str(), "rb");
    if (!in) return false;
    bool ok = true;
    while (ok && length && !StopRequested()) {
        const std::size_t count = static_cast<std::size_t>(std::min<u64>(length, buffer.size()));
        ok = std::fread(buffer.data(), 1, count, in) == count && (!out || out->Write(buffer.data(), count));
        if (ok && hash) sha256ContextUpdate(hash, buffer.data(), count);
        length -= count;
    }
    ok = ok && !length && !StopRequested() && std::fgetc(in) == EOF && !std::ferror(in);
    return std::fclose(in) == 0 && ok;
}

bool CopyExact(const std::string& path, u64 length, Out& out, std::vector<u8>& buffer) {
    return ReadExact(path, length, &out, buffer);
}

bool ImageParts(const std::string& image, u64 size, std::vector<Nup::Part>& parts) {
    struct stat status{};
    if (!size || lstat(image.c_str(), &status)) return false;
    if (S_ISREG(status.st_mode) && status.st_size > 0 && u64(status.st_size) == size) {
        parts.push_back({image, size});
        return true;
    }
    u64 bytes = 0;
    if (!S_ISDIR(status.st_mode) || !iz_layered_split_image(image.c_str(), &bytes) || bytes != size) return false;
    for (unsigned index = 0; bytes && index < 64; ++index) {
        char leaf[4];
        std::snprintf(leaf, sizeof leaf, "/%02u", index);
        const auto path = image + leaf;
        if (lstat(path.c_str(), &status) || !S_ISREG(status.st_mode) ||
            status.st_size <= 0 || u64(status.st_size) > bytes) return false;
        parts.push_back({path, u64(status.st_size)});
        bytes -= u64(status.st_size);
    }
    return !bytes;
}

bool SwitchFiles(const std::string& imported, u64 size, std::vector<Nup::Part>& parts,
                 std::vector<Nup::Part>& modules, u64& total, bool usb_source = false) {
    if (!size || size > INT64_MAX) return false;
    const auto part = [](const std::string& path) -> u64 {
        struct stat st{};
        return !lstat(path.c_str(), &st) && S_ISREG(st.st_mode) && st.st_size > 0 ? st.st_size : 0;
    };
    const std::string whole = imported + "/romfs.bin";
    struct stat image{};
    unsigned siblings = 0;
    if (usb_source) {
        if (!ImageParts(whole, size, parts)) return false;
    } else if (!br_romfs_inventory(imported.c_str(), whole.c_str(), &image, &siblings)) {
        return false;
    } else if (siblings) {
        u64 left = size;
        for (unsigned i = 0; i < siblings; ++i) {
            char name[24];
            std::snprintf(name, sizeof name, "/romfs.bin.%02u", i);
            const std::string path = imported + name;
            const u64 bytes = part(path);
            if (!bytes || bytes > left) return false;
            parts.push_back({path, bytes});
            left -= bytes;
        }
        if (left) return false;
    } else {
        u64 bytes = 0;
        if (S_ISDIR(image.st_mode)) {
            if (!iz_layered_split_image(whole.c_str(), &bytes)) return false;
        } else bytes = static_cast<u64>(image.st_size);
        if (bytes != size) return false;
        // Borrow a validated part directory as a single unit, like a regular image.
        parts.push_back({whole, bytes});
    }
    const std::string exefs = imported + "/exefs";
    DIR* dir = opendir(exefs.c_str());
    if (!dir) return false;
    bool ok = true, main = false, npdm = false;
    total = size;
    for (;;) {
        errno = 0;
        const dirent* e = readdir(dir);
        if (!e) { ok = !errno; break; }
        const std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        const std::string path = exefs + "/" + name;
        const u64 bytes = part(path);
        if (usb_source && !bytes && name.ends_with(".stub")) {
            struct stat status{};
            if (!lstat(path.c_str(), &status) && S_ISREG(status.st_mode) && !status.st_size) continue;
        }
        if (!bytes || name.find_first_of("/\\:\t\r\n") != std::string::npos || bytes > INT64_MAX - total ||
            (usb_source && modules.size() >= 64)) {
            ok = false;
            break;
        }
        main = main || name == "main";
        npdm = npdm || name == "main.npdm";
        modules.push_back({path, bytes});
        total += bytes;
    }
    return !closedir(dir) && ok && main && npdm;
}

bool SwitchCopyFiles(const std::string& imported, u64 romfs_size, std::vector<Nup::Part>& parts,
                     std::vector<Nup::Part>& modules, u64& total, bool& borrow) {
    if (!SwitchFiles(imported, romfs_size, parts, modules, total)) return false;
    borrow = parts.size() == 1 && parts.front().path == imported + "/romfs.bin";
    if (borrow) total -= romfs_size;
    return true;
}

static bool ContinueSwitchCleanup(void*, std::uint64_t checked) {
    g_done.store(checked, std::memory_order_relaxed);
    return !StopRequested();
}

static void SwitchCheckStage(const char *text, u64 total) {
    std::lock_guard lock{g_mutex};
    g_done = 0;
    g_progress.total = total;
    g_progress.stage = text;
}

bool CreateExtractWork(const std::string& into, std::string& work, std::string& error,
                       const std::string& prefix = ".unpacking-");
bool PublishExtract(std::string& work, const std::string& into, std::string& error, bool ready_before_rename = false);

bool SaveWorkReceipt(const std::string& path, const void* receipt, size_t left);
bool PublishWorkReceipt(const std::string& path, const void* receipt, size_t size);

bool FindPreparedWork(const std::string& into, const std::string& prefix, bool archive,
                      std::string& pending, std::string& error) {
    struct stat status{};
    if (!lstat(into.c_str(), &status)) {
        if (!S_ISDIR(status.st_mode) || !iz_layered_incomplete_preparation(into.c_str())) {
            error = archive ? "The game folder already exists. Its contents were kept." :
                "The prepared Switch 1 folder already exists. Its files were kept.";
            return false;
        }
        pending = into;
    } else if (errno != ENOENT) {
        error = archive ? "Could not check the prepared game folder." :
            "Could not check the prepared Switch 1 folder.";
        return false;
    }
    DIR* folder = opendir(Parent(into).c_str());
    if (!folder) {
        error = archive ? "Could not inspect earlier archive preparation." :
            "Could not inspect earlier Switch 1 preparation.";
        return false;
    }
    bool ok = true;
    while (ok) {
        errno = 0;
        const dirent* row = readdir(folder);
        if (!row) { ok = !errno; break; }
        if (std::strncmp(row->d_name, prefix.c_str(), prefix.size())) continue;
        if (!pending.empty()) {
            error = archive ? "Several unfinished folders match this game. Inspect them in Files." :
                "Several unfinished Switch 1 folders match this game. Inspect them in Files.";
            ok = false;
        } else pending = Parent(into) + '/' + row->d_name;
    }
    if (closedir(folder)) ok = false;
    if (!ok && error.empty()) error = archive ? "Could not inspect earlier archive preparation." :
        "Could not inspect earlier Switch 1 preparation.";
    return ok;
}

bool FindSwitchWork(const std::string& into, std::string& pending, std::string& error) {
    return FindPreparedWork(into, IzSwitchWork::prefix(into), false, pending, error);
}

bool KeepSwitchWork(const std::string& into, const std::string& pending,
                    const IzSwitchWork::Receipt& receipt, std::string& error) {
    const std::string retained = Parent(into) + "/.brerun-switch-recovered-" + std::to_string(armGetSystemTick());
    struct stat status{};
    const std::string imported(receipt.imported), inside = pending + '/';
    if (imported == pending || !imported.compare(0, inside.size(), inside)) {
        error = "The original import is inside the unfinished folder. Its files were kept.";
        return false;
    }
    if (lfs_in_place() || R_FAILED(fsdevCommitDevice("sdmc")) ||
        lstat(pending.c_str(), &status) || !S_ISDIR(status.st_mode) ||
        !IzSwitchWork::matches(pending, receipt) ||
        (pending == into && !iz_layered_incomplete_preparation(into.c_str())) ||
        StopRequested() || !PublishNew(pending, retained, true)) {
        error = "Could not preserve the unfinished Switch 1 folder. Its files were kept.";
        return false;
    }
    if (R_FAILED(fsdevCommitDevice("sdmc")) || !IzSwitchWork::matches(retained, receipt) ||
        !lstat(pending.c_str(), &status) || errno != ENOENT) {
        error = "Could not confirm the preserved Switch 1 folder. Inspect: " + retained;
        return false;
    }
    return true;
}

bool CheckSwitchPreparation(const std::string& into, const std::string& confirmed,
                            const IzSwitchWork::Receipt& receipt, std::string& recovery, std::string& error) {
    std::string pending;
    if (!FindSwitchWork(into, pending, error)) return false;
    if (pending.empty()) {
        if (confirmed.empty()) return true;
        error = "The unfinished Switch 1 folder changed. Inspect it before retrying.";
        return false;
    }
    struct stat status{};
    if (pending.size() >= 512 ||
        lstat(pending.c_str(), &status) || !S_ISDIR(status.st_mode) ||
        !IzSwitchWork::matches(pending, receipt)) {
        error = "Could not match the unfinished folder to this Switch 1 import. Its files were kept at " + pending;
        return false;
    }
    if (confirmed.empty()) {
        recovery = pending;
        error = "This Switch 1 game has an unfinished preparation.";
        return false;
    }
    if (pending != confirmed) {
        error = "The unfinished Switch 1 folder changed. Inspect it before retrying.";
        return false;
    }
    if (!KeepSwitchWork(into, pending, receipt, error)) return false;
    pending.clear();
    if (!FindSwitchWork(into, pending, error)) return false;
    if (pending.empty()) return true;
    error = "Another unfinished Switch 1 folder appeared. Its files were kept.";
    return false;
}

void RunSwitch(std::string imported, std::string into, u64 title, u64 romfs_size,
               std::string name, std::string replace, u64 /*reclaim*/, std::string confirmed, u64 fresh = 0) {
    g_cancel_seen = false;
    std::vector<Nup::Part> parts, modules;
    u64 total = 0;
    std::string error;
    bool borrow = false;
    bool ok = SwitchCopyFiles(imported, romfs_size, parts, modules, total, borrow);
    if (!ok) error = "Check ExeFS and RomFS on microSD. Parts may be missing, unreadable or mixed with another copy.";
    if (ok && StopRequested()) ok = false;
    IzSwitchWork::Receipt receipt{};
    std::string recovery;
    if (ok && !IzSwitchWork::make(into, imported, title, romfs_size, borrow, receipt)) {
        ok = false;
        error = "Could not identify the selected Switch 1 import and its source IDs.";
    }
    if (ok) ok = CheckSwitchPreparation(into, confirmed, receipt, recovery, error);
    if (ok && lfs_in_place()) {
        ok = false;
        error = "Could not replace the selected copy. Restore the previous donor or check the copy's protection.";
    }
    {
        std::lock_guard lock{g_mutex};
        g_progress.total = total;
        g_progress.stage = borrow ? "Preparing ExeFS to reuse the existing RomFS" : "Preparing a separate LayeredFS copy";
    }
    u64 space;
    if (ok && QueryFreeSpace("sdmc:/", space) && space < total) {
        error = "Preparation needs " + std::to_string(total - space) + " more bytes. Free space in SD card storage.";
        ok = false;
    }
    std::string work;
    if (ok) {
        ok = CreateExtractWork(into, work, error, IzSwitchWork::prefix(into));
        if (ok && !PublishWorkReceipt(work + '/' + IzSwitchWork::leaf, &receipt, sizeof receipt)) {
            ok = false;
            error = "Could not confirm the Switch 1 preparation record on the SD card.";
        }
    }
    std::vector<u8> buffer(ok ? kBlock : 0);
    if (ok) Stage("Copying the game's ExeFS");
    for (const auto& module : modules) {
        if (!ok) break;
        Out out;
        ok = out.Open(work + "/exefs/" + module.path.substr(module.path.rfind('/') + 1)) &&
             CopyExact(module.path, module.size, out, buffer) && out.Sync() && out.Close();
        if (!ok) error = "Could not copy ExeFS " + module.path.substr(module.path.rfind('/') + 1) + ".";
    }
    if (ok) ok = WriteStubs(work + "/exefs");
    if (ok && !borrow) {
        Stage("Copying or joining the game's RomFS");
        Out out;
        ok = out.OpenImage(work + "/romfs.bin", romfs_size);
        if (!ok) error = "Could not create the RomFS image or its FAT32 part directory. Check free space and the destination.";
        for (const auto& part : parts) if (ok) ok = CopyExact(part.path, part.size, out, buffer);
        ok = ok && out.written == romfs_size && out.Sync() && out.Close();
        if (!ok && error.empty()) error = "Could not finish writing the RomFS image.";
    }
    if (ok) {
        const auto npdm = ReadAll(work + "/exefs/main.npdm");
        const auto control = ReadAll(imported + "/control.nacp");
        if (control.size() >= 0x4000 && !WriteSmall(work + "/control.nacp", control.data(), 0x4000)) {
            error = "Could not retain the game's save-type metadata on the SD card.";
            ok = false;
        }
        u64 save = 0, journal = 0;
        if (!iz_switch_save_allocation_read(imported.c_str(), &save, &journal)) {
            const auto nacp = ReadAll(imported + "/control.nacp");
            if (nacp.size() >= 0x3090) {
                save = Rd64(nacp.data() + 0x3080);
                journal = Rd64(nacp.data() + 0x3088);
            }
        }
        name = name.substr(0, name.find_first_of("\r\n"));
        char info[384];
        const bool arm32 = npdm.size() >= 0x80 && !(npdm[0x0c] & 1);
        const int kind = arm32 ? 4 : 1;
        const int n = std::snprintf(info, sizeof info, "title_id=%016llx\nkind=%d\nsave=%llu\njournal=%llu\nborrow_romfs=%d\nromfs_size=%llu\ntitle=%.127s\n",
                                    static_cast<unsigned long long>(title), kind, static_cast<unsigned long long>(save),
                                    static_cast<unsigned long long>(journal), borrow ? 1 : 0,
                                    static_cast<unsigned long long>(romfs_size), name.c_str());
        ok = ok && npdm.size() >= 0x80 && !std::memcmp(npdm.data(), "META", 4) && title >> 56 == 1 &&
            (NpdmProgramId(npdm) & ~0xfffull) == title;
        if (!ok) error = "The staged NPDM did not match the selected Switch game.";
        else {
            ok = n > 0 && n < static_cast<int>(sizeof info) && WriteSmall(work + "/info.txt", info, n);
            if (ok) {
                SwitchCheckStage(borrow && fresh ? "Verifying ExeFS and the shared RomFS" : "Verifying the new prepared copy",
                                 total + (borrow && !fresh ? romfs_size : 0) +
                                 (control.size() >= 0x4000 ? 0x4000 : 0));
                IzKitCheck check{};
                iz_storage_verify_staged(imported.c_str(), work.c_str(), title, fresh, ContinueSwitchCleanup, nullptr, &check);
                ok = check.verified;
                if (!ok) error = check.message;
            }
            if (ok) {
                IzSwitchWork::Receipt current{};
                if (!IzSwitchWork::make(into, imported, title, romfs_size, borrow, current) ||
                    std::memcmp(&current, &receipt, sizeof receipt)) {
                    ok = false;
                    error = "The selected Switch 1 import IDs changed during preparation. Its source was kept.";
                }
            }
            if (ok) ok = PublishExtract(work, into, error);
        }
    }
    if (!ok && !work.empty()) RemoveTree(work);
    // PublishExtract has committed the verified directory and ready record before any old allocation is reclaimed.
    bool cleanup_pending = false;
    if (ok && !replace.empty()) {
        if (g_cancel) cleanup_pending = true;
        else {
            SwitchCheckStage("Checking the previous copy before cleanup", 0);
            cleanup_pending = lfs_in_place() ||
                !RemoveSwitchCopy(Parent(into), replace, ContinueSwitchCleanup, nullptr);
        }
    }
    std::lock_guard lock{g_mutex};
    g_progress.running = false;
    g_progress.finished = true;
    if (ok) g_progress.stage = cleanup_pending ? "New copy ready. Previous copy cleanup pending." : "Done";
    g_progress.folder = ok ? into : std::string{};
    g_progress.recovery = recovery;
    g_progress.cancelled = !ok && g_cancel_seen;
    g_progress.error = ok ? std::string{} : g_progress.cancelled ? "Preparation cancelled." :
        error.empty() ? "Could not finish the LayeredFS copy. Check the SD card and free space." : error;
}

// ---------------------------------------------------------------------------------------------
// A NUP container's game

struct NupImage {
    std::map<std::string, std::pair<u64, u32>> files;
    std::vector<u64> numbers;
    RomLayout layout;
};
struct NupPlan : NupImage {
    std::map<std::string, u64> modules;
    std::map<std::string, NupImage> addons;
    u64 total{};
};

#include "../nup_addons.inc"

bool PlanNup(Nup::Reader& r, NupToc& t, NupPlan& plan, std::string& error, const NupStop& stop) {
    if (!ReadToc(r, t, error, stop)) {
        return false;
    }
    // the game first, then its updates by version (tools/game2.py's Dump)
    std::vector<const NupPackage*> layers;
    BrNupIdentity identity{};
    BrNupEdition pair{};
    for (size_t i = 0; i < t.packages.size(); ++i) {
        const NupPackage& p = t.packages[i];
        const u8* q = t.toc.data() + 0x30 + 0x40 * i;
        if (!p.kind && !br_nup_record(&identity, &pair, p.title, Rd64(q + 32), Rd32(q + 40))) {
            error = BR_NUP_AMBIGUOUS;
            return false;
        }
    }
    if (!br_nup_confirm(&pair, t.data_at, t.declared,
            [](void* c, uint64_t at, void* dst, size_t n) { return static_cast<Nup::Reader*>(c)->ReadAt(at, dst, n); }, &r)) {
        error = BR_NUP_AMBIGUOUS;
        return false;
    }
    for (const NupPackage& p : t.packages) {
        if (p.kind == 1 && !br_nup_update_owner(&identity, p.title)) {
            error = BR_NUP_AMBIGUOUS;
            return false;
        }
    }
    for (const NupPackage& p : t.packages) {
        if (p.kind == 0 || (p.kind == 1 && br_nup_update(&identity, p.title))) {
            layers.push_back(&p);
        }
    }
    std::stable_sort(layers.begin(), layers.end(), [](const NupPackage* a, const NupPackage* b) {
        return br_nup_before(a->kind, a->title, a->version, b->kind, b->title, b->version);
    });
    if (layers.empty()) {
        error = "it has no game in it (only added content)";
        return false;
    }
    std::map<std::string, u64> files_of_path;
    for (const NupPackage* p : layers) {
        if (p->exefs != 0xFFFFFFFF) {
            std::vector<std::pair<std::string, u64>> list;
            if (!t.Walk(p->exefs, list, stop)) {
                error = "The NUP contains an invalid ExeFS tree or file entry.";
                return false;
            }
            std::map<std::string, u64> mods;
            for (auto& [name, k] : list) {
                if (stop()) return false;
                mods[name] = k;
            }
            if (mods.count("main") && br_nup_executable(&identity, p->title)) {
                plan.modules = std::move(mods);
            }
        }
        if (p->romfs != 0xFFFFFFFF) {
            std::vector<std::pair<std::string, u64>> list;
            if (!t.Walk(p->romfs, list, stop)) {
                error = "The NUP contains an invalid RomFS tree or file entry.";
                return false;
            }
            for (auto& [path, k] : list) {
                if (stop()) return false;
                files_of_path[path] = k;
            }
        }
    }
    if (!plan.modules.count("main")) {
        error = identity.mixed ? BR_NUP_NO_NATIVE : "it has no program (an exefs folder with \"main\" in it)";
        return false;
    }
    u64 image_data = 0;
    for (const auto& [path, k] : files_of_path) {
        if (stop()) return false;
        const u64 size = t.File(k).size;
        if (size > INT64_MAX - 15 || image_data > INT64_MAX - 15 - size) {
            error = "The NUP's unpacked RomFS size is out of range.";
            return false;
        }
        image_data += size + 15;
        plan.files[path] = {size, static_cast<u32>(plan.numbers.size())};
        plan.numbers.push_back(k);
    }
    if (!plan.files.empty() && !LayOut(plan.files, plan.layout, error, stop)) {
        return false;
    }
    for (const auto& [name, k] : plan.modules) {
        const u64 size = t.File(k).size;
        if (size > INT64_MAX - plan.total) {
            error = "The NUP's unpacked ExeFS size is out of range.";
            return false;
        }
        plan.total += size;
    }
    if (plan.layout.size > INT64_MAX - plan.total) {
        error = "The NUP's unpacked size is out of range.";
        return false;
    }
    plan.total += plan.layout.size;
    return PlanAddons(t, identity.title, plan, error, stop);
}

template <typename Output>
bool WriteNupRomfs(Nup::Reader& r, const NupToc& toc, const NupImage& plan, Output& out, std::string& error) {
    if (!out.Write(plan.layout.head.data(), plan.layout.head.size())) return false;
    static const u8 zeros[0x1000]{};
    u64 at = 0;
    for (const RomLayout::Piece& piece : plan.layout.order) {
        while (at < piece.offset) {
            const size_t count = std::min<u64>(piece.offset - at, sizeof zeros);
            if (StopRequested() || !out.Write(zeros, count)) return false;
            at += count;
        }
        const NupFile file = toc.File(plan.numbers[piece.source]);
        if (StopRequested() || !CopyNupFile(r, file, out, error, toc.Name(file.name_off, file.name_len))) return false;
        at += piece.size;
    }
    return out.Write(plan.layout.tail.data(), plan.layout.tail.size());
}

// Only clean up a directory created by this attempt. Older or externally created
// paths are never used as scratch space, even if their names match a failed import.
bool CreateExtractWork(const std::string& into, std::string& work, std::string& error,
                       const std::string& prefix) {
    struct stat st{};
    if (!lstat(into.c_str(), &st) || errno != ENOENT) {
        error = "The game folder already exists or could not be checked. Its contents were kept.";
        return false;
    }
    const std::string scratch = Parent(into) + '/' + prefix + std::to_string(armGetSystemTick());
    if (mkdir(scratch.c_str(), 0777)) {
        error = "The temporary game folder could not be created.";
        return false;
    }
    work = scratch;
    if (mkdir((work + "/exefs").c_str(), 0777)) {
        error = "The game's temporary ExeFS folder could not be created.";
        return false;
    }
    const std::string intent = work + "/" IZ_PREPARE_INTENT_NAME;
    const int fd = open(intent.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) {
        error = "Could not record the game preparation before writing files.";
        return false;
    }
    const char* data = IZ_PREPARE_RECORD;
    size_t left = sizeof(IZ_PREPARE_RECORD) - 1;
    while (left) {
        const ssize_t written = write(fd, data, left);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) break;
        data += written;
        left -= static_cast<size_t>(written);
    }
    const bool synced = !left && !fsync(fd);
    const bool closed = !close(fd);
    if (synced && closed && CommitStorage(work)) return true;
    error = "Could not confirm the game preparation record on the SD card.";
    return false;
}

bool SaveWorkReceipt(const std::string& path, const void* receipt, size_t left) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) return false;
    const unsigned char* data = static_cast<const unsigned char*>(receipt);
    while (left) {
        const ssize_t written = write(fd, data, left);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) break;
        data += written;
        left -= static_cast<size_t>(written);
    }
    const bool synced = !left && !fsync(fd);
    const bool closed = !close(fd);
    return synced && closed && CommitStorage(path);
}

bool PublishWorkReceipt(const std::string& path, const void* receipt, size_t size) {
    const std::string pending = path + ".pending";
    return SaveWorkReceipt(pending, receipt, size) && PublishNew(pending, path, false) && CommitStorage(path);
}

bool WriteNupIntent(const std::string& work, const std::string& source, const std::string& into,
                    u64 title, u64 bytes, std::string& error) {
    IzNupWork::Receipt receipt;
    if (!IzNupWork::make(into, source, title, bytes, receipt)) {
        error = "The NUP preparation paths are too long to record safely.";
        return false;
    }
    const bool saved = SaveWorkReceipt(work + '/' + IzNupWork::receipt_name, &receipt, sizeof receipt);
    if (!saved) error = "Could not confirm the NUP preparation record on the SD card.";
    return saved;
}

bool PublishArchiveReceipt(const std::string& work, const IzArchiveWork::Receipt& receipt) {
    return PublishWorkReceipt(work + '/' + IzArchiveWork::leaf, &receipt, sizeof receipt);
}

bool PublishExtract(std::string& work, const std::string& into, std::string& error, bool ready_before_rename) {
    struct stat st{};
    char inventory_error[192]{};
    if (!iz_layered_inventory_publish(work.c_str(), inventory_error, sizeof inventory_error)) {
        error = inventory_error;
        return false;
    }
    if (IsUsbPath(into) || ready_before_rename) {
        const std::string ready = work + "/" IZ_PREPARE_READY_NAME;
        if (StopRequested() || !PublishWorkReceipt(ready, IZ_PREPARE_RECORD, sizeof(IZ_PREPARE_RECORD) - 1) ||
            StopRequested() || !PublishNew(work, into, true)) {
            error = "Could not publish the prepared game. Existing files were kept.";
            return false;
        }
        work.clear();
        if (!CommitStorage(into)) {
            error = "The game folder was published, but storage did not confirm the write. Inspect its files.";
            return false;
        }
        return true;
    }
    if (R_FAILED(fsdevCommitDevice("sdmc"))) {
        error = "The finished files could not be confirmed on the SD card. The source was kept.";
        return false;
    }
    if (StopRequested() || !lstat(into.c_str(), &st) || errno != ENOENT || !PublishNew(work, into, true)) {
        error = "The finished game folder could not be published. Existing files were kept.";
        return false;
    }
    work.clear(); // Never delete the published folder if its final commit is uncertain.
    if (R_FAILED(fsdevCommitDevice("sdmc")) || lstat(into.c_str(), &st) || !S_ISDIR(st.st_mode)) {
        error = "The game folder was published, but its SD card commit could not be confirmed. Inspect it before retrying.";
        return false;
    }
    const std::string pending = into + "/" IZ_PREPARE_READY_TEMP_NAME;
    const std::string ready = into + "/" IZ_PREPARE_READY_NAME;
    const int fd = open(pending.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) {
        error = "The game folder was published, but its ready record could not be created. Inspect it before retrying.";
        return false;
    }
    const char* data = IZ_PREPARE_RECORD;
    size_t left = sizeof(IZ_PREPARE_RECORD) - 1;
    while (left) {
        const ssize_t written = write(fd, data, left);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) break;
        data += written;
        left -= static_cast<size_t>(written);
    }
    const bool synced = !left && !fsync(fd);
    const bool closed = !close(fd);
    if (!synced || !closed || !PublishNew(pending, ready, false)) {
        error = "The game folder was published, but its ready record could not be confirmed. Inspect it before retrying.";
        return false;
    }
    if (R_FAILED(fsdevCommitDevice("sdmc"))) {
        error = "The ready record's SD card commit could not be confirmed. Inspect the published folder before retrying.";
        return false;
    }
    return true;
}

bool UsbRomfsHeader(const std::string& image, u64 size) {
    std::vector<Nup::Part> parts;
    if (!ImageParts(image, size, parts)) return false;
    unsigned char header[80];
    std::size_t used = 0;
    for (const auto& part : parts) {
        std::FILE* file = std::fopen(part.path.c_str(), "rb");
        if (!file) return false;
        const auto count = static_cast<std::size_t>(std::min<u64>(part.size, sizeof header - used));
        const bool ok = std::fread(header + used, 1, count, file) == count;
        if (std::fclose(file) || !ok) return false;
        used += count;
        if (used == sizeof header) return romfs_image_fits(header, size);
    }
    return false;
}

void RunUsbRomfs(std::string source, std::string into, IzLayeredMetadata metadata) {
    g_cancel_seen = false;
    const u64 size = metadata.bytes;
    const u64 title = metadata.title;
    std::string work, error;
    std::vector<Nup::Part> parts, modules;
    u64 total = 0, free = 0;
    Stage(IZ_USB_STAGE_SD_SPACE);
    bool ok = !StopRequested() && SwitchFiles(source, size, parts, modules, total, true);
    if (!ok) error = "Could not read the ExeFS or all RomFS parts on USB.";
    if (ok && (!QueryFreeSpace("sdmc:/", free) || free < total || free - total < (4u << 20))) {
        error = "Could not confirm enough free space on microSD for the game.";
        ok = false;
    }
    if (ok && !lfs_in_place() && !StopRequested()) {
        {
            std::lock_guard lock{g_mutex};
            g_progress.total = total;
        }
        ok = CreateExtractWork(into, work, error, ".usb-importing-");
    } else if (ok) {
        error = "Finish the active game and restore its donor before importing.";
        ok = false;
    }
    std::vector<u8> buffer(ok ? kBlock : 0);
    Facts facts;
    if (ok) {
        facts.title_id = title;
        facts.title = metadata.name;
        facts.version = metadata.version;
        facts.nacp = ReadAll(source + "/control.nacp", 0x4000);
        facts.icon = ReadAll(source + "/icon.jpg", 2 * 1024 * 1024);
    }
    if (ok) Stage(IZ_USB_STAGE_SD_EXEFS);
    for (const auto& part : modules) {
        if (!ok) break;
        const auto leaf = part.path.substr(part.path.rfind('/') + 1);
        Out file;
        ok = file.Open(work + "/exefs/" + leaf) && CopyExact(part.path, part.size, file, buffer) &&
             file.Sync() && file.Close();
        if (!ok) error = "Could not copy ExeFS " + leaf + " to microSD.";
    }
    Sha256Context source_hash;
    sha256ContextCreate(&source_hash);
    if (ok) {
        Stage(IZ_USB_STAGE_SD_WRITE);
        Out image;
        ok = image.OpenImage(work + "/romfs.bin", size);
        for (const auto& part : parts)
            if (ok) ok = ReadExact(part.path, part.size, &image, buffer, &source_hash);
        if (ok) {
            Stage(IZ_USB_STAGE_SD_FLUSH);
            ok = image.written == size && image.Sync() && image.Close();
        }
        if (!ok) error = "Could not copy RomFS from USB to microSD.";
    }
    if (ok) {
        Stage(IZ_USB_STAGE_SD_VERIFY);
        const auto npdm = ReadAll(work + "/exefs/main.npdm", 1024 * 1024);
        Sha256Context copied_hash;
        sha256ContextCreate(&copied_hash);
        parts.clear();
        ok = title >> 56 == 1 && (NpdmProgramId(npdm) & ~0xfffull) == title &&
             UsbRomfsHeader(work + "/romfs.bin", size) && ImageParts(work + "/romfs.bin", size, parts);
        for (const auto& part : parts)
            if (ok) ok = ReadExact(part.path, part.size, nullptr, buffer, &copied_hash);
        unsigned char expected[32], actual[32];
        sha256ContextGetHash(&source_hash, expected);
        sha256ContextGetHash(&copied_hash, actual);
        ok = ok && !std::memcmp(expected, actual, sizeof expected);
        if (!ok) error = "The RomFS or game identity did not match when read back from microSD.";
    }
    if (ok) {
        ok = !StopRequested() && WriteStubs(work + "/exefs") && WriteInfo(work, facts, error, true, size);
        if (!ok && error.empty()) error = "Could not finish the game files on microSD.";
    }
    if (ok) {
        Stage(IZ_USB_STAGE_COMMIT);
        ok = PublishExtract(work, into, error, true);
    }
    if (!ok && !work.empty()) RemoveTree(work);
    std::lock_guard lock{g_mutex};
    g_progress.running = false;
    g_progress.finished = true;
    g_progress.cancelled = !ok && g_cancel_seen;
    g_progress.error = ok ? "" : g_progress.cancelled ? "Copy to microSD cancelled." : error;
    g_progress.folder = ok ? into : "";
    g_progress.stage = ok ? "Done" : "Stopped";
}

void RunNup(std::vector<Nup::Part> parts, std::string source, std::string into, u64 expected_title) {
    g_cancel_seen = false;
    std::string error;
    std::string work;
    Nup::Reader r{parts};
    NupToc toc;
    NupPlan plan;
    Facts facts;
    Nup::Info info;
    std::string ignored;
    const NupStop stop{[](void*) { return StopRequested(); }, nullptr};
    bool ok = PlanNup(r, toc, plan, error, stop);
    u64 free = 0;
    if (ok && (!QueryFreeSpace(Parent(into), free) || plan.total > free || free - plan.total < (UINT64_C(16) << 20))) {
        error = "The available space on microSD could not be confirmed or is insufficient.";
        ok = false;
    }
    if (ok) {
        {
            std::lock_guard lock{g_mutex};
            g_progress.total = plan.total;
        }
        if (Nup::Read(parts, info, ignored) && info.title_id == expected_title && info.index_digest == toc.index_digest &&
            IzNupWork::version_name_matches(into, expected_title, toc.index_digest)) {
            facts.title_id = info.title_id;
            facts.title = info.title;
            facts.publisher = info.publisher;
            facts.version = info.display_version;
            facts.nup_index = info.index_digest;
            facts.icon = info.icon;
            facts.nacp = info.nacp;
        } else {
            ok = false;
            error = "The NUP title ID or index changed during preparation.";
        }
        if (ok) ok = !StopRequested() && CreateExtractWork(into, work, error, IzNupWork::prefix(into));
        if (ok) ok = WriteNupIntent(work, source, into, expected_title, plan.total, error);
    }
    for (const auto& [name, k] : plan.modules) {
        if (!ok) {
            break;
        }
        Stage("The game's program: " + name);
        Out out;
        ok = out.Open(work + "/exefs/" + name) && CopyNupFile(r, toc.File(k), out, error, "exefs/" + name) &&
             out.Sync() && out.Close();
        if (!ok && error.empty()) {
            error = "exefs/" + name + " couldn't be written (is the card full?)";
        }
    }
    if (ok) {
        ok = WriteStubs(work + "/exefs");
        if (!ok) {
            error = "the game's program couldn't be written";
        }
    }
    if (ok && !plan.files.empty()) {
        Stage("The game's files (" + std::to_string(plan.files.size()) + ")");
        Out out;
        ok = out.OpenImage(work + "/romfs.bin", plan.layout.size) &&
            WriteNupRomfs(r, toc, plan, out, error) && out.Sync() && out.Close();
        if (ok && out.written != plan.layout.size) {
            error = "romfs.bin came out " + std::to_string(out.written) + " bytes for " + std::to_string(plan.layout.size);
            ok = false;
        }
        if (!ok && error.empty()) {
            error = "romfs.bin couldn't be written (is the card full?)";
        }
    }
    if (ok && !plan.addons.empty()) {
        const std::string root = work + "/aoc";
        ok = !mkdir(root.c_str(), 0777);
        for (const auto& [id, image] : plan.addons) {
            if (!ok || StopRequested()) { ok = false; break; }
            Stage("Preparing add-on " + id);
            const std::string folder = root + "/" + id;
            const std::string path = folder + "/romfs.bin";
            Out out;
            struct stat st{};
            ok = !mkdir(folder.c_str(), 0777) && out.OpenImage(path, image.layout.size);
            if (ok && (lstat(path.c_str(), &st) || !S_ISREG(st.st_mode))) {
                error = "This add-on needs a single RomFS file. Use Direct or a card supporting large files.";
                ok = false;
            }
            if (ok) ok = WriteNupRomfs(r, toc, image, out, error) && out.written == image.layout.size &&
                         out.Sync() && out.Close();
        }
        if (!ok && error.empty()) error = "The NUP add-ons could not be written. The source was kept.";
    }
    if (ok) {
        Stage("What the game is");
        ok = WriteInfo(work, facts, error, false, plan.layout.size);
    }
    if (ok) ok = PublishExtract(work, into, error);
    if (!ok && !work.empty()) RemoveTree(work);
    std::lock_guard lock{g_mutex};
    g_progress.running = false;
    g_progress.finished = true;
    g_progress.done = g_done;
    g_progress.cancelled = !ok && g_cancel_seen;
    g_progress.error = ok ? std::string{} : (g_progress.cancelled ? std::string{"Preparation cancelled. The original NUP was kept."} : error);
    g_progress.folder = ok ? into : std::string{};
    g_progress.stage = ok ? "Done" : "Stopped";
}

class CompareRomfs {
public:
    explicit CompareRomfs(std::vector<Nup::Part> parts) : image(std::move(parts)) {}

    bool Write(const void* data, size_t size) {
        if (!buffer) return false;
        const auto* expected = static_cast<const u8*>(data);
        while (size) {
            if (StopRequested()) return false;
            const size_t count = std::min(size, block_size);
            if (!image.ReadAt(written, buffer.get(), count)) { unreadable = true; return false; }
            differs |= std::memcmp(buffer.get(), expected, count) != 0;
            written += count;
            g_done += count;
            expected += count;
            size -= count;
        }
        return true;
    }

    u64 written{};
    bool differs{}, unreadable{};

private:
    static constexpr size_t block_size = 256 * 1024;
    Nup::Reader image;
    std::unique_ptr<u8[]> buffer{new (std::nothrow) u8[block_size]};
};

// A prepared NUP is readable only after the ready marker has been published.
// No image or program file is opened for writing during this recovery.
struct NupVerifyFiles {
    std::vector<std::pair<std::string, struct stat>> records;
    bool Remember(const std::vector<Nup::Part>& parts) {
        for (const auto& part : parts) {
            struct stat st{};
            if (lstat(part.path.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
                static_cast<u64>(st.st_size) != part.size) return false;
            records.emplace_back(part.path, st);
        }
        return true;
    }
    bool Unchanged() const {
        for (const auto& [path, before] : records) {
            struct stat now{};
            if (lstat(path.c_str(), &now) || !S_ISREG(now.st_mode) ||
                now.st_dev != before.st_dev || now.st_ino != before.st_ino ||
                now.st_size != before.st_size || now.st_mtime != before.st_mtime ||
                now.st_ctime != before.st_ctime) return false;
        }
        return true;
    }
};

bool FinishNupRecord(const std::string& folder, const PendingNup& job, const NupVerifyFiles& checked) {
    const std::string temp = folder + "/" IZ_PREPARE_READY_TEMP_NAME;
    const std::string ready = folder + "/" IZ_PREPARE_READY_NAME;
    bool pending = false;
    if (StopRequested() || !CheckPendingNup(job, folder, pending) ||
        !checked.Unchanged() || StopRequested() || !CommitStorage(folder)) return false;
    if (!pending) {
        if (!SaveWorkReceipt(temp, IZ_PREPARE_RECORD, sizeof(IZ_PREPARE_RECORD) - 1)) return false;
    } else {
        const int fd = open(temp.c_str(), O_WRONLY | O_NOFOLLOW);
        if (fd < 0) return false;
        const bool synced = fsync(fd) == 0;
        if (close(fd) || !synced || !CommitStorage(temp)) return false;
    }
    return !StopRequested() && !lfs_in_place() && checked.Unchanged() &&
           PublishNew(temp, ready, false) && CommitStorage(folder);
}

void RunNupVerify(std::vector<Nup::Part> parts, std::string folder, const PendingNup& job) {
    g_cancel_seen = false;
    bool mismatch = false;
    std::string error;
    const bool finish = job.title != 0;
    bool pending = false;
    NupVerifyFiles checked;
    if (finish) {
        Stage("Checking interrupted preparation");
        if (StopRequested() || !checked.Remember(parts) || !CheckPendingNup(job, folder, pending))
            error = "The preparation record or game files changed. The folder was kept.";
    }
    Nup::Reader source{std::move(parts)};
    NupToc toc;
    NupPlan plan;
    const NupStop stop{[](void*) { return StopRequested(); }, nullptr};
    bool ok = error.empty() && PlanNup(source, toc, plan, error, stop);
    if (ok && finish) {
        ok = toc.index_digest == job.index && plan.total == job.bytes;
        Stage("Checking program files against the NUP");
        for (const auto& [name, k] : plan.modules) {
            if (!ok || StopRequested()) { ok = false; break; }
            const auto file = toc.File(k);
            std::vector<Nup::Part> module{{folder + "/exefs/" + name, file.size}};
            if (!checked.Remember(module)) { ok = false; break; }
            CompareRomfs compare(std::move(module));
            ok = CopyNupFile(source, file, compare, error, name) &&
                 compare.written == file.size && !compare.differs && !compare.unreadable;
        }
        if (!ok && error.empty()) error = "The program does not match the NUP. All files were kept.";
    }
    std::vector<Nup::Part> image;
    if (ok && (!ImageParts(folder + "/romfs.bin", plan.layout.size, image) ||
               (finish && !checked.Remember(image)))) {
        error = "The prepared RomFS size or files changed.";
        ok = false;
    }
    if (ok) {
        {
            std::lock_guard lock{g_mutex};
            g_progress.total = finish ? plan.total : plan.layout.size;
            if (!finish) for (const auto& entry : plan.addons) g_progress.total += entry.second.layout.size;
        }
        Stage("Comparing the prepared RomFS with the NUP");
        CompareRomfs output(std::move(image));
        ok = WriteNupRomfs(source, toc, plan, output, error) && output.written == plan.layout.size;
        bool differs = output.differs;
        for (const auto& [id, addon] : plan.addons) {
            if (!ok || differs) break;
            Stage("Checking add-on " + id);
            std::vector<Nup::Part> parts;
            if (!ImageParts(folder + "/aoc/" + id + "/romfs.bin", addon.layout.size, parts) ||
                parts.size() != 1 || (finish && !checked.Remember(parts))) {
                error = "A prepared add-on is missing or has changed size. Keep the original NUP.";
                ok = false;
                break;
            }
            CompareRomfs compare(std::move(parts));
            ok = WriteNupRomfs(source, toc, addon, compare, error) && compare.written == addon.layout.size;
            differs = compare.differs;
            if (compare.unreadable) error = "Could not read the prepared add-on.";
        }
        if (ok && differs && finish) {
            ok = false;
            error = "The interrupted copy differs from the original NUP. Preserve it and retry.";
        } else if (ok && differs) {
            mismatch = true;
            const std::string marker = folder + "/" IZ_PREPARE_DAMAGED_NAME;
            const bool recorded = SaveWorkReceipt(marker, IZ_PREPARE_DAMAGED_RECORD,
                                                  sizeof(IZ_PREPARE_DAMAGED_RECORD) - 1);
            if (!recorded) iz_layered_remember_nup_damage(folder.c_str());
            error = recorded ? "The prepared RomFS differs from the original NUP. Rebuild the prepared copy." :
                "The prepared RomFS differs from the original NUP. Could not record the damage on microSD.";
            ok = false;
        } else if (output.unreadable) error = "Could not read the prepared RomFS. Reconnect storage and retry.";
    }
    if (ok && finish) {
        Stage("Finishing the verified copy");
        ok = FinishNupRecord(folder, job, checked);
        if (!ok) error = "Could not confirm the finished copy. Reopen the game to check its files.";
    }
    std::lock_guard lock{g_mutex};
    g_progress.running = false;
    g_progress.finished = true;
    g_progress.done = g_done;
    g_progress.cancelled = !ok && g_cancel_seen;
    g_progress.romfs_mismatch = mismatch;
    g_progress.error = ok ? "" : g_progress.cancelled ? "RomFS verification cancelled." :
        error.empty() ? "Could not verify the prepared RomFS." : error;
    g_progress.stage = ok ? "Done" : "Stopped";
}

// ---------------------------------------------------------------------------------------------
// An NSP file's game (tools/nsp.py)

using Keys = std::map<std::string, std::vector<u8>>;

bool LoadKeys(const std::string& path, Keys& keys) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        return false;
    }
    char line[512];
    while (std::fgets(line, sizeof line, f)) {
        char* eq = std::strchr(line, '=');
        if (!eq) {
            continue;
        }
        std::string k{line, static_cast<std::size_t>(eq - line)}, v{eq + 1};
        const auto trim = [](std::string& s) {
            while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\n' || s.back() == '\t')) {
                s.pop_back();
            }
            std::size_t a = 0;
            while (a < s.size() && (s[a] == ' ' || s[a] == '\t')) {
                ++a;
            }
            s = s.substr(a);
        };
        trim(k);
        trim(v);
        for (char& c : k) {
            c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        }
        std::vector<u8> bytes;
        bool hex = v.size() % 2 == 0 && !v.empty();
        for (std::size_t i = 0; hex && i < v.size(); i += 2) {
            const auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
            const int a = nib(v[i]), b = nib(v[i + 1]);
            if (a < 0 || b < 0) {
                hex = false;
                break;
            }
            bytes.push_back(static_cast<u8>(a << 4 | b));
        }
        if (hex) {
            keys[k] = std::move(bytes);
        }
    }
    std::fclose(f);
    return true;
}

const std::vector<u8>* Key(const Keys& keys, const std::string& name, std::size_t size) {
    const auto it = keys.find(name);
    return it == keys.end() || it->second.size() != size ? nullptr : &it->second;
}

std::string Hex2(int v) {
    char t[4];
    std::snprintf(t, sizeof t, "%02x", v & 0xFF);
    return t;
}

struct Pfs0Entry {
    u64 offset, size; // From the PFS0's start.
};

using ReadFn = std::function<bool(u64 at, void* to, std::size_t n)>;

bool Pfs0(const ReadFn& read, std::map<std::string, Pfs0Entry>& out) {
    u8 head[16];
    if (!read(0, head, 16) || std::memcmp(head, "PFS0", 4) != 0) {
        return false;
    }
    const u32 n = Rd32(head + 4), strsize = Rd32(head + 8);
    if (n > 4096 || strsize > (1u << 20)) {
        return false;
    }
    std::vector<u8> table(n * 24 + strsize + 1, 0);
    if (!read(16, table.data(), table.size() - 1)) {
        return false;
    }
    const u64 data = 16 + n * 24ull + strsize;
    for (u32 k = 0; k < n; ++k) {
        const u8* e = table.data() + k * 24;
        const u32 name = Rd32(e + 16);
        if (name >= strsize) {
            return false;
        }
        const char* text = reinterpret_cast<const char*>(table.data() + n * 24 + name);
        const u64 pos = Rd64(e), len = Rd64(e + 8);
        if (!*text || !std::memchr(text, 0, strsize - name) || pos > UINT64_MAX - data ||
            len > UINT64_MAX - data - pos || !out.emplace(text, Pfs0Entry{data + pos, len}).second) return false;
    }
    return true;
}

/// Read an archive through one logical stream, including numbered parts.
struct File {
    IzSwitchArchive* archive{};
    bool borrowed{};
    ~File() { if (!borrowed) iz_archive_destroy(archive); }
    bool Open(const std::string& path) {
        iz_archive_destroy(archive);
        archive = iz_archive_create(path.c_str());
        return archive != nullptr;
    }
    bool ReadAt(u64 at, void* to, std::size_t n) {
        return archive && iz_archive_read(archive, at, to, n);
    }
};

struct Section {
    int index{}, fs{}, hash{}, crypto{};
    u64 start{}, end{};
    u8 ctr[8]{};          // The counter's upper half, as the counter has it (big endian).
    u64 data_off{}, data_size{};
    bool has_data{};
    bool packed{};        // Compressed (LZ4 in blocks): its table, by offset and size
    u64 packed_off{}, packed_size{};
    bool sparse{};
    bool patch{};         // An update's patch (BKTR)
    u64 rel_off{}, rel_size{}, sub_off{}, sub_size{};
};

class Nca {
public:
    Nca(File& f, u64 base, u64 size) : f{f}, base{base}, size{size} {}

    /// The header read with the keys. False, with `why`, when it can't be.
    bool Open(const Keys& keys, const std::map<std::string, std::vector<u8>>& title_keys) {
        const auto* hk = Key(keys, "header_key", 32);
        if (!hk) {
            why = "prod.keys has no header_key";
            return false;
        }
        std::vector<u8> enc(0xC00);
        h.resize(0xC00);
        if (!f.ReadAt(base, enc.data(), enc.size())) {
            why = "it can't be read";
            return false;
        }
        Aes128XtsContext xts;
        aes128XtsContextCreate(&xts, hk->data(), hk->data() + 16, false);
        for (u64 s = 0; s < 6; ++s) {
            aes128XtsContextResetSector(&xts, s, true);
            aes128XtsDecrypt(&xts, h.data() + s * 0x200, enc.data() + s * 0x200, 0x200);
        }
        if (std::memcmp(h.data() + 0x200, "NCA3", 4) != 0) {
            why = "its header isn't one this reads (wrong keys, or an NCA of another kind)";
            return false;
        }
        content_type = h[0x205];
        program_id = Rd64(h.data() + 0x210);
        const int generation = std::max(h[0x206], h[0x220]);
        const int key_index = std::max(generation - 1, 0);
        const u8* rights = h.data() + 0x230;
        bool any = false;
        for (int k = 0; k < 16; ++k) {
            any = any || rights[k];
        }
        if (any) {
            const auto it = title_keys.find(std::string{reinterpret_cast<const char*>(rights), 16});
            const auto* kek = Key(keys, "titlekek_" + Hex2(key_index), 16);
            if (it == title_keys.end()) {
                why = "its title key is in a ticket this NSP doesn't have";
            } else if (!kek) {
                why = "prod.keys has no titlekek_" + Hex2(key_index) + " (keys from a firmware older than the game?)";
            } else {
                Aes128Context ecb;
                aes128ContextCreate(&ecb, kek->data(), false);
                aes128DecryptBlock(&ecb, key, it->second.data());
                has_key = true;
            }
        } else {
            const auto* kaek = Key(keys, "key_area_key_application_" + Hex2(key_index), 16);
            if (!kaek) {
                why = "prod.keys has no key_area_key_application_" + Hex2(key_index);
            } else {
                Aes128Context ecb;
                aes128ContextCreate(&ecb, kaek->data(), false);
                aes128DecryptBlock(&ecb, key, h.data() + 0x300 + 0x20);
                has_key = true;
            }
        }
        for (int i = 0; i < 4; ++i) {
            const u32 start = Rd32(h.data() + 0x240 + i * 0x10), end = Rd32(h.data() + 0x244 + i * 0x10);
            if (!end) {
                continue;
            }
            const u8* fh = h.data() + 0x400 + i * 0x200;
            Section s;
            s.index = i;
            s.start = start * 0x200ull;
            s.end = end * 0x200ull;
            s.fs = fh[2];
            s.hash = fh[3];
            s.crypto = fh[4];
            for (int k = 0; k < 8; ++k) {
                s.ctr[k] = fh[0x147 - k];
            }
            if (fh[3] == 2) {
                s.data_off = Rd64(fh + 0x40);
                s.data_size = Rd64(fh + 0x48);
                s.has_data = true;
            } else if (fh[3] == 3 && std::memcmp(fh + 8, "IVFC", 4) == 0) {
                s.data_off = Rd64(fh + 8 + 0x10 + 5 * 0x18);
                s.data_size = Rd64(fh + 8 + 0x10 + 5 * 0x18 + 8);
                s.has_data = true;
            }
            if (std::memcmp(fh + 0x188, "BKTR", 4) == 0 && Rd64(fh + 0x180)) {
                s.packed = true;
                s.packed_off = Rd64(fh + 0x178);
                s.packed_size = Rd64(fh + 0x180);
            }
            for (int k = 0x148; k < 0x178; ++k) {
                s.sparse = s.sparse || fh[k];
            }
            if (std::memcmp(fh + 0x110, "BKTR", 4) == 0 && std::memcmp(fh + 0x130, "BKTR", 4) == 0) {
                s.patch = true;
                s.rel_off = Rd64(fh + 0x100);
                s.rel_size = Rd64(fh + 0x108);
                s.sub_off = Rd64(fh + 0x120);
                s.sub_size = Rd64(fh + 0x128);
            }
            sections.push_back(s);
        }
        return true;
    }

    /// n bytes at pos in the section, decrypted with AES-CTR (upper: the counter's upper half; the section's own if null).
    bool Raw(const Section& s, u64 pos, u8* to, std::size_t n, const u8* upper = nullptr) {
        if (!has_key) {
            return false;
        }
        pos += s.start;
        const u64 from = pos & ~u64{15}, to_end = (pos + n + 15) & ~u64{15};
        buf.resize(static_cast<std::size_t>(to_end - from));
        if (!f.ReadAt(base + from, buf.data(), buf.size())) {
            return false;
        }
        u8 ctr[16];
        std::memcpy(ctr, upper ? upper : s.ctr, 8);
        const u64 block = from >> 4;
        for (int k = 0; k < 8; ++k) {
            ctr[8 + k] = static_cast<u8>(block >> (56 - 8 * k));
        }
        Aes128CtrContext c;
        aes128CtrContextCreate(&c, key, ctr);
        aes128CtrCrypt(&c, buf.data(), buf.data(), buf.size());
        std::memcpy(to, buf.data() + (pos & 15), n);
        return true;
    }

    /// n bytes at off in the section's data, decrypted.
    bool Read(const Section& s, u64 off, u8* to, std::size_t n) {
        const u64 pos = s.data_off + off;
        if (s.patch) {
            return Patched(s, pos, to, n);
        }
        if (s.crypto == 1) {
            return f.ReadAt(base + s.start + pos, to, n);
        }
        if (s.crypto == 3) {
            return Raw(s, pos, to, n);
        }
        why = "a section is encrypted in a way this doesn't read (type " + std::to_string(s.crypto) + ")";
        return false;
    }

    // An update's patch: where each stretch of the patched RomFS is (in the patch, or in the game's own), and the counter each
    // stretch of the patch was encrypted with.
    Nca* under{};
    const Section* under_section{};

    bool Tables(const Section& s) {
        if (tables_read) {
            return true;
        }
        tables_read = true;
        std::vector<u8> t(static_cast<std::size_t>(s.rel_size));
        if (!Raw(s, s.rel_off, t.data(), t.size())) {
            return false;
        }
        const u32 buckets = Rd32(t.data() + 4);
        patched_size = Rd64(t.data() + 8);
        for (u32 b = 0; b < buckets; ++b) {
            const std::size_t at = 0x4000 * (b + 1);
            if (at + 0x10 > t.size()) {
                return false;
            }
            const u32 count = Rd32(t.data() + at + 4);
            for (u32 e = 0; e < count; ++e) {
                const u8* p = t.data() + at + 0x10 + e * 0x14;
                if (p + 0x14 > t.data() + t.size()) {
                    return false;
                }
                where.push_back({Rd64(p), Rd64(p + 8), Rd32(p + 16)});
            }
        }
        std::vector<u8> c(static_cast<std::size_t>(s.sub_size));
        if (!Raw(s, s.sub_off, c.data(), c.size())) {
            return false;
        }
        const u32 cb = Rd32(c.data() + 4);
        for (u32 b = 0; b < cb; ++b) {
            const std::size_t at = 0x4000 * (b + 1);
            if (at + 0x10 > c.size()) {
                return false;
            }
            const u32 count = Rd32(c.data() + at + 4);
            for (u32 e = 0; e < count; ++e) {
                const u8* p = c.data() + at + 0x10 + e * 0x10;
                if (p + 0x10 > c.data() + c.size()) {
                    return false;
                }
                counters.push_back({Rd64(p), Rd32(p + 12)});
            }
        }
        counters.push_back({s.rel_off, static_cast<u32>(s.ctr[4]) << 24 | static_cast<u32>(s.ctr[5]) << 16 |
                                           static_cast<u32>(s.ctr[6]) << 8 | s.ctr[7]});
        return !where.empty();
    }

    bool Patched(const Section& s, u64 pos, u8* to, std::size_t n) {
        if (!Tables(s)) {
            why = "the update's patch tables can't be read";
            return false;
        }
        while (n) {
            auto it = std::upper_bound(where.begin(), where.end(), pos, [](u64 p, const Where& w) { return p < w.virt; });
            if (it == where.begin()) {
                return false;
            }
            --it;
            const u64 end = it + 1 != where.end() ? (it + 1)->virt : patched_size;
            if (end <= pos) {
                return false;
            }
            const std::size_t take = static_cast<std::size_t>(std::min<u64>(n, end - pos));
            u64 src = it->phys + (pos - it->virt);
            if (!it->in_patch) {
                if (!under || !under_section) {
                    why = "this is an update: it needs the game it is over";
                    return false;
                }
                if (!under->Raw(*under_section, src, to, take)) {
                    return false;
                }
            } else {
                std::size_t left = take;
                u8* p = to;
                while (left) {
                    auto c = std::upper_bound(counters.begin(), counters.end(), src, [](u64 v, const Counter& k) { return v < k.at; });
                    if (c == counters.begin()) {
                        return false;
                    }
                    --c;
                    const u64 stop = c + 1 != counters.end() ? (c + 1)->at : src + left;
                    const std::size_t part = static_cast<std::size_t>(std::min<u64>(left, stop - src));
                    u8 upper[8];
                    std::memcpy(upper, s.ctr, 4);
                    upper[4] = static_cast<u8>(c->value >> 24);
                    upper[5] = static_cast<u8>(c->value >> 16);
                    upper[6] = static_cast<u8>(c->value >> 8);
                    upper[7] = static_cast<u8>(c->value);
                    if (!Raw(s, src, p, part, upper)) {
                        return false;
                    }
                    src += part;
                    p += part;
                    left -= part;
                }
            }
            pos += take;
            to += take;
            n -= take;
        }
        return true;
    }

    File& f;
    u64 base, size;
    std::vector<u8> h;
    int content_type{-1};
    u64 program_id{};
    u8 key[16]{};
    bool has_key{};
    std::string why;
    std::vector<Section> sections;

private:
    struct Where {
        u64 virt, phys;
        u32 in_patch;
    };
    struct Counter {
        u64 at;
        u32 value;
    };
    std::vector<u8> buf;
    bool tables_read{};
    u64 patched_size{};
    std::vector<Where> where;
    std::vector<Counter> counters;
};

struct Nsp {
    File file;
    std::vector<std::unique_ptr<Nca>> ncas;
    Nca* program{};
    Nca* control{};
    std::string why; // Why no program could be opened.
    // Every game in it (a game card of a collection has several): its title, and the size of its largest program NCA.
    std::map<u64, u64> programs;
};

bool IsPatch(const Nca& n) {
    for (const Section& s : n.sections) {
        if (s.patch) {
            return true;
        }
    }
    return false;
}

/// An NSP, or a game card's dump (XCI: its "secure" partition's NCAs, their keys in their own key area). `want`: which game,
/// when it holds more than one (0: the largest). A game card may carry the game's update too: its program then is the update's,
/// over the game's.
bool OpenNsp(const std::string& path, const Keys& keys, Nsp& nsp, std::string& error, u64 want = 0) {
    if (!nsp.file.borrowed && !nsp.file.Open(path)) {
        error = "the archive can't be opened; check that its parts are present and numbered consecutively";
        return false;
    }
    std::map<std::string, Pfs0Entry> files;
    u8 magic[4];
    if (!nsp.file.ReadAt(0, magic, sizeof magic)) {
        error = "Could not read the archive header. Check the first part.";
        return false;
    }
    if (std::memcmp(magic, "PFS0", sizeof magic) != 0) {
        const auto add = [](void *ctx, const char *name, uint64_t offset, uint64_t size) {
            auto &entries = *static_cast<std::map<std::string, Pfs0Entry> *>(ctx);
            return entries.emplace(name, Pfs0Entry{offset, size}).second;
        };
        if (!iz_archive_visit_xci(nsp.file.archive, add, &files)) {
            error = "Invalid or incomplete XCI. Check the secure partition and the sequence of parts.";
            return false;
        }
    } else if (!Pfs0([&](u64 at, void* to, std::size_t n) { return nsp.file.ReadAt(at, to, n); }, files)) {
        error = "it isn't an NSP file (no PFS0 header)";
        return false;
    }
    std::map<std::string, std::vector<u8>> title_keys;
    for (const auto& [name, e] : files) {
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".tik") == 0 && e.size >= 0x2C0 && e.size < 0x10000) {
            std::vector<u8> t(static_cast<std::size_t>(e.size));
            // (a ticket with an RSA-2048 signature, common: its title key block at 0x180, its rights id at 0x2A0)
            if (nsp.file.ReadAt(e.offset, t.data(), t.size()) && Rd32(t.data()) == 0x10004 && t[0x281] == 0) {
                title_keys[std::string{reinterpret_cast<const char*>(t.data() + 0x2A0), 16}].assign(t.begin() + 0x180, t.begin() + 0x190);
            }
        }
    }
    for (const auto& [name, e] : files) {
        if (name.size() <= 4 || name.compare(name.size() - 4, 4, ".nca") != 0) {
            continue;
        }
        auto nca = std::make_unique<Nca>(nsp.file, e.offset, e.size);
        if (!nca->Open(keys, title_keys)) {
            nsp.why = nca->why;
            continue;
        }
        if (nca->content_type == 0) {
            u64& largest = nsp.programs[nca->program_id & ~0xFFFull];
            largest = std::max(largest, e.size);
        }
        nsp.ncas.push_back(std::move(nca));
    }
    // the game: the one asked for, else the largest
    u64 game = 0, most = 0;
    for (const auto& [t, size] : nsp.programs) {
        if (want ? t == (want & ~0xFFFull) : size > most) {
            game = t;
            most = size;
        }
    }
    Nca* base = nullptr;
    Nca* patch = nullptr;
    for (const auto& nca : nsp.ncas) {
        if ((nca->program_id & ~0xFFFull) != game) {
            continue;
        }
        if (nca->content_type == 0) {
            Nca*& which = IsPatch(*nca) ? patch : base;
            if (!which || nca->size > which->size) {
                which = nca.get();
            }
        } else if (nca->content_type == 2 && (!nsp.control || (nca->program_id & 0x800))) {
            nsp.control = nca.get(); // (an update's control data, when the card has it: its name and version are the newer)
        }
    }
    if (patch && base) {
        for (const Section& s : base->sections) {
            if (s.fs == 0 && s.has_data && !patch->under_section) {
                patch->under = base;
                patch->under_section = &s;
            }
        }
        nsp.program = patch;
    } else {
        nsp.program = base ? base : patch;
    }
    if (nsp.program && !nsp.program->has_key) {
        nsp.why = nsp.program->why;
    }
    if (!nsp.program) {
        error = "no program could be opened in it" + (nsp.why.empty() ? std::string{} : ": " + nsp.why);
        return false;
    }
    if (!nsp.program->has_key) {
        error = nsp.program->why;
        return false;
    }
    return true;
}

/// LZ4 (a block of it): out must be exactly as large as the block unpacks to.
bool Lz4(const u8* in, std::size_t n, u8* out, std::size_t size) {
    std::size_t i = 0, o = 0;
    while (i < n) {
        const u8 token = in[i++];
        std::size_t lit = token >> 4;
        if (lit == 15) {
            u8 b;
            do {
                if (i >= n) {
                    return false;
                }
                b = in[i++];
                lit += b;
            } while (b == 255);
        }
        if (i + lit > n || o + lit > size) {
            return false;
        }
        std::memcpy(out + o, in + i, lit);
        i += lit;
        o += lit;
        if (i >= n) {
            break; // (the last sequence has literals only)
        }
        if (i + 2 > n) {
            return false;
        }
        const std::size_t offset = in[i] | in[i + 1] << 8;
        i += 2;
        std::size_t len = token & 15;
        if (len == 15) {
            u8 b;
            do {
                if (i >= n) {
                    return false;
                }
                b = in[i++];
                len += b;
            } while (b == 255);
        }
        len += 4;
        if (offset == 0 || offset > o || o + len > size) {
            return false;
        }
        for (std::size_t k = 0; k < len; ++k, ++o) {
            out[o] = out[o - offset];
        }
    }
    return o == size;
}

/// The size of a RomFS section once written out: a compressed one's unpacked size, from its table of blocks.
u64 RomfsSize(Nca& nca, const Section& s) {
    if (!s.packed) {
        return s.data_size;
    }
    u8 head[16];
    return nca.Read(s, s.packed_off, head, sizeof head) ? Rd64(head + 8) : s.data_size;
}

static constexpr const char* kSparseRomfs =
    "This image has a sparse RomFS. LayeredFS needs a complete, non-sparse image. The original was kept.";

/// The program NCA's RomFS section written out as a game reads it: as it is, or a compressed one unpacked.
bool WriteNspRomfs(Nca& nca, const Section& s, Out& out, bool usb, bool to_sd, std::string& error) {
    if (s.sparse || (nca.under_section && nca.under_section->sparse)) {
        error = kSparseRomfs;
        return false;
    }
    if (!s.packed) {
        std::vector<u8> block(usb ? kBlock : 16u << 20);
        for (u64 at = 0; at < s.data_size; at += block.size()) {
            if (StopRequested()) {
                error = "stopped";
                return false;
            }
            const std::size_t take = static_cast<std::size_t>(std::min<u64>(block.size(), s.data_size - at));
            if (usb) Stage(IZ_USB_STAGE_READ);
            if (!nca.Read(s, at, block.data(), take)) {
                error = "its RomFS can't be read" + (nca.why.empty() ? std::string{} : ": " + nca.why);
                return false;
            }
            if (StopRequested()) {
                error = "stopped";
                return false;
            }
            if (usb) Stage(to_sd ? IZ_USB_STAGE_SD_WRITE : IZ_USB_STAGE_WRITE);
            if (!out.Write(block.data(), take)) {
                error = "romfs.bin couldn't be written (is the card full?)";
                return false;
            }
        }
        return true;
    }
    // compressed: a run of blocks, each kept as it was, as zeros or as LZ4; a table at the end says which, and where each goes
    if (usb) Stage(IZ_USB_STAGE_READ);
    std::vector<u8> t(static_cast<std::size_t>(s.packed_size));
    if (!nca.Read(s, s.packed_off, t.data(), t.size())) {
        error = "its RomFS's table of blocks can't be read";
        return false;
    }
    struct Entry {
        u64 virt, phys;
        u8 kind;
        u32 kept;
    };
    std::vector<Entry> entries;
    const u64 total = Rd64(t.data() + 8);
    const u32 buckets = Rd32(t.data() + 4);
    for (u32 k = 0; k < buckets; ++k) {
        const std::size_t at = 0x4000 * (k + 1);
        if (at + 0x10 > t.size()) {
            break;
        }
        const u32 count = Rd32(t.data() + at + 4);
        for (u32 e = 0; e < count; ++e) {
            const u8* p = t.data() + at + 0x10 + e * 0x18;
            if (p + 0x18 > t.data() + t.size()) {
                break;
            }
            entries.push_back({Rd64(p), Rd64(p + 8), p[16], Rd32(p + 20)});
        }
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.virt < b.virt; });
    std::vector<u8> plain, packed;
    u64 written = 0;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (StopRequested()) {
            error = "stopped";
            return false;
        }
        const Entry& e = entries[i];
        const u64 n = (i + 1 < entries.size() ? entries[i + 1].virt : total) - e.virt;
        if (e.virt != written || n > (1ull << 31)) {
            error = "its RomFS's table of blocks has a gap";
            return false;
        }
        plain.resize(static_cast<std::size_t>(n));
        bool ok = true;
        if (e.kind == 1) {
            if (usb) Stage(IZ_USB_STAGE_UNPACK);
            std::fill(plain.begin(), plain.end(), 0);
        } else if (e.kind == 0) {
            if (usb) Stage(IZ_USB_STAGE_READ);
            ok = nca.Read(s, e.phys, plain.data(), plain.size());
        } else if (e.kind == 3) {
            if (usb) Stage(IZ_USB_STAGE_READ);
            packed.resize(e.kept);
            ok = nca.Read(s, e.phys, packed.data(), packed.size());
            if (ok) {
                if (usb) Stage(IZ_USB_STAGE_UNPACK);
                ok = Lz4(packed.data(), packed.size(), plain.data(), plain.size());
            }
        } else {
            error = "a block of its RomFS is compressed in a way this doesn't know";
            return false;
        }
        if (!ok) {
            error = "a block of its RomFS can't be read";
            return false;
        }
        if (usb) Stage(to_sd ? IZ_USB_STAGE_SD_WRITE : IZ_USB_STAGE_WRITE);
        if (!out.Write(plain.data(), plain.size())) {
            error = "romfs.bin couldn't be written (is the card full?)";
            return false;
        }
        written += n;
    }
    return true;
}

/// A small RomFS image's root files: {name: bytes} (the control NCA's: control.nacp, icon_*.dat).
std::map<std::string, std::vector<u8>> RomfsRoot(const std::vector<u8>& image) {
    std::map<std::string, std::vector<u8>> out;
    if (image.size() < 0x50 || Rd64(image.data()) != 0x50) {
        return out;
    }
    const u64 table = Rd64(image.data() + 7 * 8), table_size = Rd64(image.data() + 8 * 8), data = Rd64(image.data() + 9 * 8);
    if (table + table_size > image.size()) {
        return out;
    }
    for (u64 at = 0; at + 0x20 <= table_size;) {
        const u8* e = image.data() + table + at;
        const u64 off = Rd64(e + 8), n = Rd64(e + 16);
        const u32 name = Rd32(e + 28);
        if (name > 0x300 || at + 0x20 + name > table_size) {
            break;
        }
        if (data + off + n <= image.size()) {
            out[std::string{reinterpret_cast<const char*>(e + 0x20), name}].assign(image.begin() + static_cast<long>(data + off),
                                                                                    image.begin() + static_cast<long>(data + off + n));
        }
        at += 0x20 + ((name + 3) & ~3u);
    }
    return out;
}

Facts ControlFacts(Nca* control, u64 title_id) {
    Facts facts;
    facts.title_id = title_id;
    if (!control || !control->has_key) {
        return facts;
    }
    for (const Section& s : control->sections) {
        if (s.fs != 0 || !s.has_data || s.data_size > (64u << 20)) {
            continue;
        }
        std::vector<u8> image(static_cast<std::size_t>(s.data_size));
        if (!control->Read(s, 0, image.data(), image.size())) {
            continue;
        }
        auto files = RomfsRoot(image);
        facts.nacp = files["control.nacp"];
        Nup::FromNacp(facts.nacp, facts.title, facts.publisher, facts.version);
        const auto en = files.find("icon_AmericanEnglish.dat");
        for (const auto& [name, bytes] : files) {
            if (name.rfind("icon_", 0) == 0 && bytes.size() > 2 && bytes[0] == 0xFF && bytes[1] == 0xD8 && facts.icon.empty()) {
                facts.icon = bytes;
            }
        }
        if (en != files.end() && en->second.size() > 2 && en->second[0] == 0xFF) {
            facts.icon = en->second;
        }
        break;
    }
    return facts;
}

bool FindArchiveWork(const std::string& into, std::string& pending, std::string& error) {
    return FindPreparedWork(into, IzArchiveWork::prefix(into), true, pending, error);
}

bool KeepArchiveWork(const std::string& into, const std::string& pending, const IzArchiveWork::Receipt& receipt,
                     std::string& error) {
    const std::string retained = Parent(into) + "/.brerun-archive-recovered-" + std::to_string(armGetSystemTick());
    struct stat status{};
    const std::string inside = pending + '/';
    const std::string source(receipt.source), update(receipt.update);
    if (source == pending || update == pending || !source.compare(0, inside.size(), inside) ||
        !update.compare(0, inside.size(), inside)) {
        error = "An archive or update is inside the unfinished folder. Its files were kept.";
        return false;
    }
    if (!CommitStorage(pending) || lstat(pending.c_str(), &status) || !S_ISDIR(status.st_mode) ||
        !IzArchiveWork::matches(pending, receipt) ||
        (pending == into && !iz_layered_incomplete_preparation(into.c_str())) ||
        StopRequested() || !PublishNew(pending, retained, true)) {
        error = "Could not preserve the unfinished archive folder. Its files were kept.";
        return false;
    }
    if (!CommitStorage(pending) || !IzArchiveWork::matches(retained, receipt) ||
        !lstat(pending.c_str(), &status) || errno != ENOENT) {
        error = "Could not confirm the preserved archive folder. Inspect: " + retained;
        return false;
    }
    return true;
}

bool CheckArchivePreparation(const std::string& into, const std::string& confirmed,
                             const IzArchiveWork::Receipt& receipt, std::string& recovery, std::string& error) {
    if (IsUsbPath(into) && confirmed.empty()) {
        // A stopped USB job may never have written its ownership record.
        // Leave those hidden folders alone and use fresh scratch space when
        // there is no existing destination to protect.
        struct stat status{};
        if (lstat(into.c_str(), &status) && errno == ENOENT) return true;
    }
    std::string pending;
    if (!FindArchiveWork(into, pending, error)) return false;
    if (pending.empty()) {
        if (confirmed.empty()) return true;
        error = "The unfinished archive folder changed. Inspect it before retrying.";
        return false;
    }
    struct stat status{};
    if (pending.size() >= IZ_ARCHIVE_PATH_CAP || lstat(pending.c_str(), &status) ||
        !S_ISDIR(status.st_mode) || !IzArchiveWork::matches(pending, receipt)) {
        error = "Could not match the unfinished folder to this archive and update. Its files were kept at " + pending;
        return false;
    }
    if (confirmed.empty()) {
        recovery = pending;
        error = "This archive has an unfinished preparation.";
        return false;
    }
    if (pending != confirmed) {
        error = "The unfinished archive folder changed. Inspect it before retrying.";
        return false;
    }
    pending.clear();
    if (!KeepArchiveWork(into, confirmed, receipt, error)) return false;
    if (!FindArchiveWork(into, pending, error)) return false;
    if (pending.empty()) return true;
    error = "Another unfinished folder appeared. Its files were kept.";
    return false;
}

bool ArchiveSourcesStillMatch(const std::string& path, const std::string& update,
                              const IzArchiveWork::Receipt& receipt) {
    File current, patch;
    IzArchiveWork::Identity base{}, newer{};
    return current.Open(path) && IzArchiveWork::identify(current.archive, base) &&
        IzArchiveWork::same(receipt.base, base) &&
        (update.empty() || (patch.Open(update) && IzArchiveWork::identify(patch.archive, newer) &&
                           IzArchiveWork::same(receipt.patch, newer)));
}

void RunNsp(std::string path, std::string update_path, std::string keys_path, std::string into, u64 want,
            std::string confirmed) {
    g_cancel_seen = false;
    const bool usb = IsUsbPath(into);
    const bool usb_input = IsUsbPath(path);
    const bool usb_to_sd = usb_input && !usb;
    std::string error;
    std::string work;
    Keys keys;
    Nsp nsp, update;
    bool ok = LoadKeys(keys_path, keys);
    if (!ok) {
        error = "the console's keys can't be read: " + keys_path;
    }
    ok = ok && OpenNsp(path, keys, nsp, error, want);
    Nca* program = nsp.program;
    if (ok && !update_path.empty()) {
        // the game as its update leaves it: the update's program (an update brings all of it), and the game's RomFS with the
        // update's patch over it
        Stage("Reading the update");
        ok = OpenNsp(update_path, keys, update, error, program->program_id);
        if (!ok) {
            error = "its update: " + error;
        } else {
            // (over the game's own files: the game's program, not an update the dump already had)
            Nca* base = program->under ? program->under : program;
            for (const Section& s : base->sections) {
                if (s.fs == 0 && s.has_data && !update.program->under_section) {
                    update.program->under = base;
                    update.program->under_section = &s;
                }
            }
            program = update.program;
            if (update.control) {
                nsp.control = update.control;
            }
        }
    }
    const Section* exefs = nullptr;
    const Section* romfs = nullptr;
    std::map<std::string, Pfs0Entry> modules;
    if (ok) {
        bool sparse_code = false;
        for (const Section& s : program->sections) {
            if (s.fs == 1 && s.has_data && !exefs) {
                if (s.sparse) {
                    sparse_code = true;
                    continue;
                }
                std::map<std::string, Pfs0Entry> inner;
                if (Pfs0([&](u64 at, void* to, std::size_t n) { return program->Read(s, at, static_cast<u8*>(to), n); }, inner) &&
                    inner.count("main")) {
                    exefs = &s;
                    modules = std::move(inner);
                }
            } else if (s.fs == 0 && s.has_data && !romfs) {
                romfs = &s;
            }
        }
        if (!exefs) {
            error = sparse_code ?
                "This image has a sparse ExeFS. LayeredFS needs a complete, non-sparse image. The original was kept." :
                "its program has no code this can read";
            ok = false;
        } else if (romfs && (romfs->sparse || (program->under_section && program->under_section->sparse))) {
            // Do not reserve space or create work files for a layout the writer cannot read.
            error = kSparseRomfs;
            ok = false;
        } else if (romfs && romfs->patch && !program->under) {
            error = "this NSP is an update: put the game's own NSP on the card, and this one beside it";
            ok = false;
        }
    }
    if (ok && (usb || usb_input) && (program->program_id >> 56 != 1 || !romfs || !modules.count("main.npdm"))) {
        error = "USB preparation requires a Switch 1 base game with main.npdm and a complete RomFS image.";
        ok = false;
    }
    if (ok) {
        for (const auto& [name, entry] : modules) {
            if (!iz_external_component(name.c_str())) {
                error = "The game's ExeFS contains an invalid file entry.";
                ok = false;
                break;
            }
        }
    }
    IzArchiveWork::Receipt receipt{};
    std::string recovery;
    if (ok && !IzArchiveWork::make(into, path, update_path, want ? want : program->program_id,
                                    nsp.file.archive, update.file.archive, receipt)) {
        error = "Could not identify all parts of the archive and update.";
        ok = false;
    }
    if (ok) ok = CheckArchivePreparation(into, confirmed, receipt, recovery, error);
    u64 expected_romfs_size = 0;
    if (ok) {
        u64 total = 0;
        for (const auto& [name, e] : modules) {
            total += e.size;
        }
        expected_romfs_size = romfs ? RomfsSize(*program, *romfs) : 0; // (a compressed one: its size unpacked)
        total += expected_romfs_size;
        {
            std::lock_guard lock{g_mutex};
            g_progress.total = total;
        }
        if (usb || usb_input) Stage(usb_to_sd ? IZ_USB_STAGE_SD_SPACE : IZ_USB_STAGE_SPACE);
        const u64 free = FreeSpace(Parent(into) + "/");
        if ((usb_to_sd && !free) || (free && (free < total || free - total < (64ull << 20)))) {
            error = "it needs " + std::to_string(total >> 20) + " MB on the card once unpacked (its files are compressed in the NSP), and " +
                    std::to_string(free >> 20) + " MB is free";
            ok = false;
        }
    }
    if (ok) {
        ok = CreateExtractWork(into, work, error, IzArchiveWork::prefix(into));
        if (ok && !PublishArchiveReceipt(work, receipt)) {
            error = "Could not confirm the archive preparation record on the SD card.";
            ok = false;
        }
    }
    for (const auto& [name, e] : modules) {
        if (!ok) {
            break;
        }
        if (usb_to_sd) Stage(IZ_USB_STAGE_SD_EXEFS);
        else Stage("The game's program: " + name);
        std::vector<u8> bytes(static_cast<std::size_t>(std::min<u64>(e.size, kBlock)));
        Out out;
        ok = out.Open(work + "/exefs/" + name);
        for (u64 offset = 0; ok && offset < e.size;) {
            const size_t count = static_cast<size_t>(std::min<u64>(bytes.size(), e.size - offset));
            ok = !StopRequested() && e.offset <= UINT64_MAX - offset &&
                 program->Read(*exefs, e.offset + offset, bytes.data(), count) && out.Write(bytes.data(), count);
            offset += count;
        }
        ok = ok && out.Sync() && out.Close();
        if (!ok) {
            error = "exefs/" + name + " couldn't be read or written";
        }
    }
    if (ok) {
        ok = WriteStubs(work + "/exefs");
        if (!ok) {
            error = "the game's program couldn't be written";
        }
    }
    if (ok && romfs) {
        Stage("The game's files");
        Out out;
        const u64 size = expected_romfs_size;
        ok = size && out.OpenImage(work + "/romfs.bin", size) &&
             WriteNspRomfs(*program, *romfs, out, usb || usb_input, usb_to_sd, error) &&
             out.written == size;
        if (ok) {
            if (usb || usb_input) Stage(usb_to_sd ? IZ_USB_STAGE_SD_FLUSH : IZ_USB_STAGE_FLUSH);
            ok = out.Sync() && out.Close();
        }
        if (!ok && error.empty()) {
            error = "romfs.bin couldn't be written (is the card full?)";
        }
    }
    if (ok) {
        Stage("What the game is");
        // NSP/XCI programs with the Switch 1 title namespace stay Switch 1,
        // regardless of the main module's first instruction. Native 04 games
        // and the independent NUP path retain their existing classification.
        ok = WriteInfo(work, ControlFacts(nsp.control, program->program_id), error,
                       program->program_id >> 56 == 1, expected_romfs_size);
    }
    if (ok && (usb || usb_input)) Stage(IZ_USB_STAGE_VERIFY);
    if (ok && !ArchiveSourcesStillMatch(path, update_path, receipt)) {
        error = "The archive or update changed. The unfinished files were kept.";
        ok = false;
    }
    if (ok && usb_to_sd && !UsbRomfsHeader(work + "/romfs.bin", expected_romfs_size)) {
        error = "The RomFS written to microSD has an invalid header or size.";
        ok = false;
    }
    if (ok && (usb || usb_input)) Stage(IZ_USB_STAGE_COMMIT);
    if (ok) ok = PublishExtract(work, into, error, usb_to_sd);
    const bool removed = !ok && (usb || usb_input) && !work.empty() && RemoveTree(work);
    std::lock_guard lock{g_mutex};
    g_progress.running = false;
    g_progress.finished = true;
    g_progress.done = g_done;
    g_progress.cancelled = !ok && g_cancel_seen;
    g_progress.error = ok ? std::string{} : (g_progress.cancelled ?
        (removed ? "Preparation cancelled." : "Preparation stopped.") : error);
    g_progress.folder = ok ? into : std::string{};
    g_progress.recovery = recovery;
    g_progress.stage = ok ? "Done" : "Stopped";
}

void JoinExtractThread() {
    if (!g_thread_started) return;
    pthread_join(g_thread, nullptr);
    g_thread_started = false;
}

template <typename Task>
bool StartTask(std::string& error, Task task) {
    std::lock_guard thread_lock{g_thread_mutex};
    std::lock_guard lock{g_mutex};
    if (g_progress.running) {
        error = "a game is being unpacked already";
        return false;
    }
    JoinExtractThread();
    Task* work = new (std::nothrow) Task(std::move(task));
    if (!work) {
        error = "Not enough memory to start the preparation task.";
        return false;
    }
    g_progress = Progress{};
    g_progress.running = true;
    g_progress.stage = "Reading the container";
    g_done = 0;
    g_cancel = false;
    const int rc = pthread_create(&g_thread, nullptr, [](void* context) -> void* {
        std::unique_ptr<Task> run(static_cast<Task*>(context));
        (*run)();
        return nullptr;
    }, work);
    if (rc) {
        delete work;
        g_progress = Progress{};
        error = "Could not start the preparation task (system error " + std::to_string(rc) + ").";
        return false;
    }
    g_thread_started = true;
    return true;
}

} // namespace

bool SwitchEditionProgram(const std::string& imported) {
    const auto npdm = ReadAll(imported + "/exefs/main.npdm");
    const u64 program = nx2_npdm_program_id(npdm.data(), npdm.size());
    if (npdm.size() > 0x0C && !std::memcmp(npdm.data(), "META", 4) && !(npdm[0x0C] & 1)) return false;
    return program ? program >> 56 == 4 : MainFirstWord(imported) == 1;
}

static std::string SwitchPinPath(const std::string& root, u64 title) {
    char name[24];
    std::snprintf(name, sizeof name, ".keep-%016llx", static_cast<unsigned long long>(title));
    return root + '/' + name;
}

bool SwitchPinned(const std::string& root, u64 title) {
    struct stat st{};
    return !lstat(SwitchPinPath(root, title).c_str(), &st) || errno != ENOENT;
}

bool SetSwitchPinned(const std::string& root, u64 title, bool pinned) {
    if (!title) return false;
    const auto path = SwitchPinPath(root, title);
    if (!pinned) return !unlink(path.c_str()) || errno == ENOENT;
    if (mkdir(Parent(root).c_str(), 0777) && errno != EEXIST) return false;
    if (mkdir(root.c_str(), 0777) && errno != EEXIST) return false;
    if (std::FILE* pin = std::fopen(path.c_str(), "ab")) return std::fclose(pin) == 0;
    return false;
}

static bool SwitchCopyInfo(const std::string& root, const std::string& folder, SwitchCopy& copy, time_t& updated) {
    static const char hex[] = "0123456789abcdef";
    const char* leaf = folder.c_str();
    if (folder.size() != 33 || leaf[16] != '-' ||
        std::strspn(leaf, hex) != 16 || std::strspn(leaf + 17, hex) != 16) return false;
    const u64 title = std::strtoull(leaf, nullptr, 16);
    if (SwitchPinned(root, title)) return false;
    const std::string path = root + '/' + folder;
    struct stat st{};
    if (lstat(path.c_str(), &st) || !S_ISDIR(st.st_mode)) return false;
    updated = st.st_mtime;
    std::FILE* info = std::fopen((path + "/info.txt").c_str(), "rb");
    if (!info) return false;
    char text[384];
    const size_t size = std::fread(text, 1, sizeof text - 1, info);
    const bool read = std::fgetc(info) == EOF && !std::ferror(info);
    std::fclose(info);
    if (!read) return false;
    text[size] = 0;
    char header[64];
    const int n = std::snprintf(header, sizeof header, "title_id=%016llx\nkind=",
                                static_cast<unsigned long long>(title));
    if (n <= 0 || size < static_cast<size_t>(n) + 2 || std::memcmp(text, header, n) ||
        (text[n] != '1' && text[n] != '3' && text[n] != '4') || text[n + 1] != '\n') return false;
    if (std::strstr(text, "\nborrow_romfs=1\n") && !lstat((path + "/romfs.bin").c_str(), &st)) return false;
    copy = {.folder = folder, .name = {}, .title = title};
    if (const char* name = std::strstr(text, "\ntitle=")) {
        name += sizeof("\ntitle=") - 1;
        copy.name.assign(name, std::strcspn(name, "\r\n"));
    }
    return true;
}

bool PreviousSwitchCopy(const std::string& root, const char* keep, u64 keep_title, SwitchCopy& copy) {
    DIR* dir = opendir(root.c_str());
    if (!dir) return false;
    copy = {};
    time_t latest = 0;
    while (const dirent* e = readdir(dir)) {
        SwitchCopy candidate;
        time_t updated;
        if (!SwitchCopyInfo(root, e->d_name, candidate, updated) || candidate.title == keep_title ||
            (keep && root + '/' + candidate.folder == keep)) continue;
        if (copy.folder.empty() || updated > latest || (updated == latest && candidate.folder < copy.folder)) {
            latest = updated;
            copy = std::move(candidate);
        }
    }
    closedir(dir);
    return !copy.folder.empty();
}

bool RemoveSwitchCopy(const std::string& root, const std::string& folder, IzStorageProgress progress, void* context) {
    return iz_storage_cleanup_previous(root.c_str(), folder.c_str(), progress, context);
}

bool StartNup(const std::vector<Nup::Part>& parts, const std::string& source, const std::string& into,
              std::uint64_t title, std::string& error) {
    return StartTask(error, [parts = parts, source = source, into = into, title]() mutable {
        RunNup(std::move(parts), std::move(source), std::move(into), title);
    });
}

bool StartNupVerify(const std::vector<Nup::Part>& parts, const std::string& folder, std::string& error,
                    const PendingNup& job) {
    return StartTask(error, [parts = parts, folder = folder, job = job]() mutable {
        RunNupVerify(std::move(parts), std::move(folder), job);
    });
}

bool StartSwitch(const std::string& imported, const std::string& into, std::uint64_t title, std::uint64_t romfs_size,
                 const char* name, const char* replace, std::uint64_t reclaim, std::string& error,
                 const std::string& confirmed, u64 fresh) {
    return StartTask(error, [imported = imported, into = into, title, romfs_size, name = std::string(name),
                             replace = std::string(replace), reclaim, confirmed = confirmed, fresh]() mutable {
        RunSwitch(std::move(imported), std::move(into), title, romfs_size, std::move(name),
                  std::move(replace), reclaim, std::move(confirmed), fresh);
    });
}

bool StartUsbRomfs(const std::string& source, const std::string& into, const IzLayeredMetadata& metadata,
                   std::string& error) {
    if (!IsUsbPath(source) || !into.starts_with("sdmc:/" IZ_USB_SD_LIBRARY "/") ||
        metadata.title >> 56 != 1 || (metadata.kind != 1 && metadata.kind != 4) || !metadata.bytes) {
        error = "Select a prepared Switch 1 game on USB.";
        return false;
    }
    return StartTask(error, [source = source, into = into, metadata]() mutable {
        RunUsbRomfs(std::move(source), std::move(into), metadata);
    });
}

bool StartNsp(const std::string& nsp, const std::string& update, const std::string& keys, const std::string& into, std::uint64_t want,
              std::string& error, const std::string& confirmed) {
    return StartTask(error, [nsp = nsp, update = update, keys = keys, into = into, want, confirmed = confirmed]() mutable {
        RunNsp(std::move(nsp), std::move(update), std::move(keys), std::move(into), want, std::move(confirmed));
    });
}

// A library hint only. The actual launch still validates the selected program and donor.
static bool ArchiveArm32(Nca& program, u64 title) {
    if (title >> 56 != 1 || program.program_id != title || program.content_type != 0) return false;
    for (const Section& section : program.sections) {
        if (section.fs != 1 || !section.has_data || section.patch || section.packed || section.sparse) continue;
        auto read = [&](u64 off, void* dest, std::size_t n) {
            return off <= section.data_size && n <= section.data_size - off &&
                program.Read(section, off, static_cast<u8*>(dest), n);
        };
        std::map<std::string, Pfs0Entry> files;
        if (!Pfs0(read, files) || !files.count("main")) continue;
        auto meta = files.find("main.npdm");
        if (meta == files.end() || meta->second.size < 0x80 || meta->second.size > 1024 * 1024) continue;
        std::vector<u8> bytes(meta->second.size);
        if (read(meta->second.offset, bytes.data(), bytes.size()) &&
            nx2_npdm_program_id(bytes.data(), bytes.size()) == title) return !(bytes[0xc] & 1);
    }
    return false;
}

bool Games(const std::string& path, const std::string& keys_path, std::vector<Title>& out, std::string& error, IzSwitchArchive* stream) {
    Keys keys;
    if (!LoadKeys(keys_path, keys)) {
        error = "the console's keys can't be read: " + keys_path;
        return false;
    }
    Nsp nsp;
    if (stream) {
        nsp.file.archive = stream;
        nsp.file.borrowed = true;
    }
    if (!OpenNsp(path, keys, nsp, error)) {
        return false;
    }
    for (const auto& [title, size] : nsp.programs) {
        Nca* control = nullptr;
        bool arm32 = false;
        for (const auto& nca : nsp.ncas) {
            if (!stream && !arm32) arm32 = ArchiveArm32(*nca, title);
            if (nca->content_type == 2 && (nca->program_id & ~0xFFFull) == title && (!control || (nca->program_id & 0x800))) {
                control = nca.get();
            }
        }
        const Facts facts = ControlFacts(control, title);
        // The title declares whether it wants to open the user selector itself.
        out.push_back({title, facts.title, size, facts.nacp.size() >= 0x3070 && facts.nacp[0x3025] == 0, arm32});
    }
    return true;
}

Progress Look() {
    std::lock_guard lock{g_mutex};
    Progress p = g_progress;
    p.done = g_done;
    return p;
}

void Cancel() {
    g_cancel = true;
}

void Clear() {
    std::lock_guard thread_lock{g_thread_mutex};
    std::lock_guard lock{g_mutex};
    if (!g_progress.running) {
        JoinExtractThread();
        g_progress = Progress{};
    }
}

void Stop() {
    std::lock_guard thread_lock{g_thread_mutex};
    Cancel();
    JoinExtractThread();
    std::lock_guard lock{g_mutex};
    g_progress = Progress{};
}

bool SwitchSize(const std::string& imported, std::uint64_t romfs_size, std::uint64_t& bytes) {
    std::vector<Nup::Part> parts, modules;
    bool borrow;
    return SwitchCopyFiles(imported, romfs_size, parts, modules, bytes, borrow);
}

bool QueryFreeSpace(const std::string& path, std::uint64_t& bytes) {
    struct statvfs st;
    if (statvfs(path.c_str(), &st) == 0 && st.f_frsize && st.f_bavail <= UINT64_MAX / st.f_frsize) {
        bytes = static_cast<u64>(st.f_bavail) * st.f_frsize;
        return true;
    }
    FsFileSystem* sd = path.starts_with("sdmc:/") ? fsdevGetDeviceFileSystem("sdmc") : nullptr;
    s64 space;
    if (!sd || R_FAILED(fsFsGetFreeSpace(sd, "/", &space)) || space < 0) return false;
    bytes = static_cast<u64>(space);
    return true;
}

std::uint64_t FreeSpace(const std::string& path) {
    std::uint64_t bytes = 0;
    QueryFreeSpace(path, bytes);
    return bytes;
}

bool NupSize(const std::vector<Nup::Part>& parts, std::uint64_t& size, std::string& error,
             IzNupCancel cancelled, void* context) {
    Nup::Reader r{parts};
    NupToc toc;
    NupPlan plan;
    const NupStop stop{cancelled, context};
    if (!PlanNup(r, toc, plan, error, stop)) {
        if (stop()) error = "NUP check cancelled.";
        return false;
    }
    size = plan.total;
    return true;
}

} // namespace Extract
