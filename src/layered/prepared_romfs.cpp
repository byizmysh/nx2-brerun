#include "../install_layout.h"
// SPDX-License-Identifier: GPL-2.0-or-later
#include "prepared_romfs.h"
#include "modsets.h"
#include "resource_io.hpp"
#include "../romfs_layout.h"
#include "../direct_view.h"
#include "../romfs_header.h"
#include "save_slot.h"
extern "C" {
#include "../nup.h"
#include "../sd_entry_count.h"
#ifdef __SWITCH__
#include <switch/crypto/sha256.h>
#include <switch/runtime/devices/fs_dev.h>
#endif
}
#ifndef __SWITCH__
#include <openssl/evp.h>
#endif
#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <sys/statvfs.h>
#include <vector>

namespace {
using namespace brerun_resources;
using std::string;
using std::vector;
using Bytes = vector<unsigned char>;
constexpr unsigned None = UINT32_MAX;
constexpr size_t Block = 256 * 1024;
constexpr size_t MaxNodes = 150000, MaxNames = 24 * 1024 * 1024;
#ifdef IZ_ROMFS_TEST
extern "C" void iz_romfs_checkpoint(const char *);
extern "C" uint64_t iz_romfs_free(const char *);
constexpr uint64_t Chunk = 16384;
#else
void iz_romfs_checkpoint(const char *) {}
constexpr uint64_t Chunk = 0xff000000ULL;
uint64_t iz_romfs_free(const char *dir) {
    struct statvfs space{};
    if (statvfs(dir, &space)) return 0;
    uint64_t block = space.f_frsize ? space.f_frsize : space.f_bsize;
    return block && space.f_bavail <= UINT64_MAX / block ? block * space.f_bavail : 0;
}
#endif

struct Digest {
#ifdef __SWITCH__
    Sha256Context ctx;
    Digest() { sha256ContextCreate(&ctx); }
    void add(const void *p, size_t n) { sha256ContextUpdate(&ctx, p, n); }
#else
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    bool ok = ctx && EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr);
    ~Digest() { EVP_MD_CTX_free(ctx); }
    void add(const void *p, size_t n) { ok = ok && EVP_DigestUpdate(ctx, p, n); }
#endif
    void field(const string &s) {
        unsigned char n[8];
        iz_put64(n, s.size());
        add(n, 8);
        add(s.data(), s.size());
    }
    string finish() {
        unsigned char hash[32];
#ifdef __SWITCH__
        sha256ContextGetHash(&ctx, hash);
#else
        unsigned n = 0;
        if (!ok || !EVP_DigestFinal_ex(ctx, hash, &n) || n != 32) return {};
#endif
        const char digits[] = "0123456789abcdef";
        string out;
        for (auto v : hash) {
            out += digits[v >> 4];
            out += digits[v & 15];
        }
        return out;
    }
};
struct Work {
    IzPrepareStop stop;
    IzPrepareNote note;
    void *user;
    char *message;
    size_t room;
    Bytes buf = Bytes(Block);
    bool fail(const char *s) {
        if (message && room && !*message) std::snprintf(message, room, "%s", s);
        return false;
    }
    bool running() { return !stop || !stop(user) || fail("Preparation cancelled."); }
    void status(const char *s) {
        if (note) note(user, s);
    }
};

bool children(const string &root, vector<string> &names) {
    if (kind(root) != Kind::dir) return false;
    const size_t start = names.size();
    uint64_t expected = 0;
    // The SD service exposes a second count. Keep other devices on their own iterator.
#ifdef __SWITCH__
    const bool counted = root.compare(0, 6, "sdmc:/") == 0;
#else
    const bool counted = true;
#endif
    if (counted && (!br_sd_entry_count(root.c_str(), &expected) || expected > MaxNodes)) return false;
    DIR *dir = opendir(root.c_str());
    if (!dir) return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        const auto *e = readdir(dir);
        if (!e) {
            ok = !errno;
            break;
        }
        string n(e->d_name);
        if (n != "." && n != "..") names.push_back(n);
        if (names.size() > MaxNodes) {
            ok = false;
            break;
        }
    }
    if (closedir(dir) || !ok || (counted && names.size() - start != expected)) return false;
    std::sort(names.begin(), names.end());
    return std::adjacent_find(names.begin(), names.end()) == names.end();
}
string part_name(size_t n) {
    char text[3] = {char('0' + n / 10), char('0' + n % 10), 0};
    return text;
}

// Keep one descriptor per active image; reads can cross arbitrary FAT32 part boundaries.
struct Image {
    struct Part {
        string name;
        uint64_t end;
    };
    vector<Part> parts;
    uint64_t size = 0;
    size_t current = SIZE_MAX;
    uint64_t cursor = 0;
    FILE *f = nullptr;
    ~Image() {
        if (f) std::fclose(f);
    }
    bool open(const string &path) {
        vector<string> paths;
        if (kind(path) == Kind::dir) {
            vector<string> names;
            if (!children(path, names) || names.empty() || names.size() > 64) return false;
            for (size_t i = 0; i < names.size(); ++i) {
                if (names[i] != part_name(i)) return false;
                paths.push_back(path + "/" + names[i]);
            }
        } else
            paths.push_back(path);
        for (const auto &p : paths) {
            struct stat st{};
            if (lstat(p.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
                (!st.st_size && paths.size() > 1) || uint64_t(st.st_size) > INT64_MAX - size)
                return false;
            size += uint64_t(st.st_size);
            parts.push_back({p, size});
        }
        return true;
    }
    bool read(uint64_t at, void *memory, size_t n) {
        auto *out = static_cast<unsigned char *>(memory);
        if (at > size || n > size - at) return false;
        while (n) {
            auto iter = std::upper_bound(parts.begin(), parts.end(), at,
                                         [](uint64_t offset, const Part &part) { return offset < part.end; });
            size_t i = size_t(iter - parts.begin());
            if (i == parts.size()) return false;
            if (!f || current != i) {
                if (f) std::fclose(f);
                if (kind(iter->name) != Kind::file) {
                    f = nullptr;
                    return false;
                }
                f = std::fopen(iter->name.c_str(), "rb");
                if (!f) return false;
                current = i;
                cursor = i ? parts[i - 1].end : 0;
            }
            size_t take = std::min<uint64_t>(n, iter->end - at);
            if ((at!=cursor && fseeko(f, at - (i ? parts[i - 1].end : 0), SEEK_SET)) ||
                std::fread(out, 1, take, f) != take) {
                cursor=UINT64_MAX;
                return false;
            }
            cursor=at+take;
            n -= take;
            at += take;
            out += take;
        }
        return true;
    }
    string hash(Work &w, bool ordinary = false) {
        Digest h;
        for (uint64_t at = 0; at < size;) {
            size_t n = std::min<uint64_t>(w.buf.size(), size - at);
            if (!w.running() || !read(at, w.buf.data(), n) || (!at && ordinary && code_signature(w.buf.data(), n)))
                return {};
            h.add(w.buf.data(), n);
            at += n;
        }
        return h.finish();
    }
};
struct Entry {
    int image; // -1 for a file supplied by a loose resource directory
    uint64_t at, size;
    string source;
    bool dir;
};
struct Tree {
    std::map<string, Entry> nodes;
    std::map<string, string> spellings;
    size_t names = 0;
    bool put(const string &path, Entry node) {
        if (path.size() > 768) return false;
        auto found = nodes.find(path);
        if (found != nodes.end()) {
            if (found->second.dir != node.dir) return false;
            found->second = std::move(node);
            return true;
        }
        if (nodes.size() == MaxNodes || path.size() > MaxNames - names ||
            !spellings.emplace(fold(path), path).second)
            return false;
        nodes.emplace(path, std::move(node));
        names += path.size();
        return true;
    }
};

struct Record {
    string name;
    unsigned parent, sibling, child, file, hash_next;
    uint64_t at, size;
    bool linked = false, hashed = false;
};
using Records = std::map<unsigned, Record>;
struct Tables {
    Records dirs, files;
    uint64_t data, total;
    std::array<std::pair<uint64_t, uint64_t>, 4> sections;
    static bool name_ok(const string &s) {
        return s != "." && s != ".." && s.find('/') == string::npos && s.find('\\') == string::npos &&
               s.find('\0') == string::npos && utf8(s);
    }
    bool records(Records &result, const Bytes &b, bool dir) {
        const unsigned fixed = dir ? 24 : 32;
        size_t pos = 0;
        while (pos < b.size()) {
            if (result.size() >= MaxNodes || b.size() - pos < fixed) return false;
            auto p = b.data() + pos;
            unsigned n = iz_le32(p + fixed - 4);
            size_t step = fixed + ((uint64_t(n) + 3) & ~uint64_t(3));
            if (step > b.size() - pos || n > 255 || (!n && (!dir || pos))) return false;
            Record rec{};
            rec.name.assign(reinterpret_cast<const char *>(p + fixed), n);
            if (!name_ok(rec.name)) return false;
            rec.parent = iz_le32(p);
            rec.sibling = iz_le32(p + 4);
            rec.hash_next = iz_le32(p + fixed - 8);
            if (dir) {
                rec.child = iz_le32(p + 8);
                rec.file = iz_le32(p + 12);
            } else {
                rec.at = iz_le64(p + 8);
                rec.size = iz_le64(p + 16);
                if (rec.at > total - data || rec.size > total - data - rec.at) return false;
                rec.at += data;
                for (auto [off, len] : sections)
                    if (rec.size && len && rec.at < off + len && off < rec.at + rec.size) return false;
            }
            result.emplace(unsigned(pos), std::move(rec));
            pos += step;
        }
        return true;
    }
    bool buckets(const Bytes &hash, Records &items) {
        if (hash.empty() || hash.size() % 4) return false;
        size_t count = 0;
        for (size_t i = 0; i < hash.size() / 4; ++i) {
            unsigned off = iz_le32(hash.data() + i * 4);
            while (off != None) {
                auto p = items.find(off);
                if (p == items.end() || p->second.hashed) return false;
                auto &rec = p->second;
                unsigned h = rec.parent ^ 123456789u;
                for (unsigned char c : rec.name)
                    h = ((h >> 5) | (h << 27)) ^ c;
                if (h % (hash.size() / 4) != i) return false;
                rec.hashed = true;
                ++count;
                off = rec.hash_next;
            }
        }
        return count == items.size();
    }
    bool walk(Tree &tree, int image, const string &prefix, unsigned id, unsigned depth, Work &w) {
        if (depth > 64 || !w.running()) return false;
        auto &d = dirs.at(id);
        std::set<string> names;
        for (bool dir : {false, true}) {
            unsigned off = dir ? d.child : d.file;
            auto &rows = dir ? dirs : files;
            while (off != None) {
                auto it = rows.find(off);
                if (it == rows.end()) return false;
                auto &n = it->second;
                if (n.linked || n.parent != id || n.name.empty() || !names.insert(n.name).second) return false;
                n.linked = true;
                string path = prefix.empty() ? n.name : prefix + "/" + n.name;
                if (!tree.put(path, {image, n.at, n.size, {}, dir}) ||
                    (dir && !walk(tree, image, path, off, depth + 1, w)))
                    return false;
                off = n.sibling;
            }
        }
        return true;
    }
    template <class Reader> bool load(Tree &tree, Reader &image, int index, Work &w) {
        unsigned char header[80];
        if (!image.read(0, header, sizeof header) || !romfs_image_fits(header, image.size)) return false;
        data = iz_le64(header + 72);
        total = image.size;
        std::array<Bytes, 4> table;
        size_t bytes = 0;
        for (size_t i = 0; i < 4; ++i) {
            auto off = iz_le64(header + 8 + 16 * i), len = iz_le64(header + 16 + 16 * i);
            if (len > NUP_TOC_LIMIT - bytes) return false;
            sections[i] = {off, len};
            bytes += len;
            table[i].resize(len);
            if (!w.running() || !image.read(off, table[i].data(), len)) return false;
        }
        if (!records(dirs, table[1], true) || !records(files, table[3], false) || !buckets(table[0], dirs) ||
            !buckets(table[2], files))
            return false;
        auto root = dirs.find(0);
        if (root == dirs.end() || !root->second.name.empty() || root->second.parent ||
            root->second.sibling != None)
            return false;
        root->second.linked = true;
        if (!walk(tree, index, "", 0, 0, w)) return false;
        auto reached = [](const auto &pair) { return pair.second.linked; };
        return std::all_of(dirs.begin(), dirs.end(), reached) && std::all_of(files.begin(), files.end(), reached);
    }
};

#include "romfs_sequential.inc"

struct Inputs {
    explicit Inputs(Work &work) : w(work) {}
    Work &w;
    Tree tree;
    SourceImage images[2];
    Digest signature;
    string key, expected;
    bool streaming = false, sealed = false, failed = false;
    Bytes overlay_fields;

    bool seal_sources() {
        if (sealed) return true;
        for (auto &image:images) if (!image.finish(w,signature)) return false;
        if (!overlay_fields.empty()) signature.add(overlay_fields.data(),overlay_fields.size());
        Bytes{}.swap(overlay_fields);
        sealed=true;
        return true;
    }

    // Preserve the v1 signature order (images before loose files). If the
    // metadata budget fills, finish the input pass and stream further fields.
    bool field(const string &value) {
        if (streaming) return true;
        if (!sealed && overlay_fields.size()+8+value.size()>128*1024 && !seal_sources()) return false;
        if (sealed) signature.field(value);
        else {
            unsigned char length[8];
            iz_put64(length,value.size());
            overlay_fields.insert(overlay_fields.end(),length,length+8);
            overlay_fields.insert(overlay_fields.end(),value.begin(),value.end());
        }
        return true;
    }
    bool seal() {
        if (!key.empty()) return true;
        if (!seal_sources()) return false;
        key=signature.finish();
        return !key.empty();
    }

    bool scan_loose(const string &root, const string &prefix, bool flat, unsigned depth) {
        vector<string> names;
        if (depth > 24 || !w.running() || !children(root, names)) return false;
        for (const auto &name : names) {
            if (flat && iz_modset_flat_metadata(name.c_str())) continue;
            const auto relative = prefix.empty() ? name : prefix + "/" + name;
            const auto path = root + "/" + name;
            if (!safe_path(relative)) return w.fail("A loose file is outside the supported resource formats.");
            bool dir = kind(path) == Kind::dir;
            if (!field(dir ? "dir" : "file") || !field(relative)) return false;
            if (dir) {
                if (!tree.put(relative, {-1, 0, 0, {}, true}) || !scan_loose(path, relative, false, depth + 1))
                    return false;
            } else {
                Image file;
                if (kind(path) != Kind::file || !file.open(path)) return false;
                if (streaming) {
                    if (!tree.put(relative, {-1, 0, file.size, path, false})) return false;
                    continue;
                }
                auto digest = file.hash(w, true);
                if (digest.empty() || !tree.put(relative, {-1, 0, file.size, path, false})) return false;
                if (!field(digest)) return false;
            }
        }
        return true;
    }
    static bool visit(void *ctx, const char *path, bool flat) {
        auto &in = *static_cast<Inputs *>(ctx);
        return in.field("loose") && in.field(path) && in.scan_loose(path, "", flat, 0);
    }
    bool load(const string &home, const char *borrowed, const string &data) {
        if (kind(home) != Kind::dir || kind(data) != Kind::dir)
            return w.fail("Prepare the game and its data folder first.");
        signature.field("brerun-romfs-cache-1");
        string base = borrowed && *borrowed ? borrowed : home + "/romfs.bin";
        string layer = home + "/romfs.layer.bin";
        for (int i = 0; i < 2; ++i) {
            auto &path = i ? layer : base;
            if (i && kind(path) == Kind::missing) break;
            Tables t;
            if (!images[i].open(path) || !t.load(tree, images[i], i, w) || (!i && t.files.empty()))
                return w.fail(
                    "The base or update is not a complete readable RomFS. Check all image parts and file tables.");
            images[i].path=path;
        }
        auto loose = home + "/romfs";
        if (kind(loose) != Kind::missing && !visit(this, loose.c_str(), false))
            return w.fail("Could not read the game's loose resource overlay.");
        char reason[256] = {};
        if (iz_modsets_visit(data.c_str(), nullptr, visit, this, reason,
                             sizeof reason) < 0)
            return w.fail(reason[0] ? reason : "Could not read the selected mod sets.");
        return true;
    }
};

struct Output {
    Output(const string &name, bool parts, Work &work) : path(name), split(parts), w(work) {}
    string path;
    bool split;
    Work &w;
    int fd = -1;
    uint64_t at = 0;
    Digest digest;
    ~Output() {
        if (fd >= 0) close(fd);
    }
    // Hold short files and alignment bytes together. Never keep a carry
    // across a FAT boundary. Large contiguous writes bypass the buffer.
    static constexpr size_t Capacity=Block<Chunk ? Block : Chunk;
    std::unique_ptr<unsigned char[]> pending;
    size_t used=0;
    bool flush() {
        if (!used) return true;
        if (!w.running() || !write_all(fd,pending.get(),used)) return false;
        used=0;
        return true;
    }
    bool append(const unsigned char *p,size_t n) {
        if (n>=Capacity) return flush() && write_all(fd,p,n);
        if (!pending) pending.reset(new (std::nothrow) unsigned char[Capacity]);
        if (!pending) return write_all(fd,p,n);
        if (n>Capacity-used && !flush()) return false;
        std::memcpy(pending.get()+used,p,n);
        used+=n;
        return true;
    }
    bool finish_part() {
        if (fd < 0) return !used;
        bool ok = flush() && !fsync(fd);
        int old = fd;
        fd = -1;
        return !close(old) && ok;
    }
    bool write(const void *p, size_t n) {
        const auto *from = static_cast<const unsigned char *>(p);
        while (n) {
            if (!w.running()) return false;
            if (!path.empty() && fd < 0) {
                auto name = split ? path + "/" + part_name(at / Chunk) : path;
                fd = open(name.c_str(), O_WRONLY | O_EXCL | O_CREAT, 0666);
                if (fd < 0) return false;
            }
            size_t take = std::min<uint64_t>(n, Chunk - at % Chunk);
            if (fd >= 0 && !append(from, take)) return false;
            digest.add(from, take);
            at += take;
            n -= take;
            from += take;
            if (!(at % Chunk) && !finish_part()) return false;
        }
        return true;
    }
    bool pad(uint64_t to) {
        static const unsigned char zero[16] = {};
        return at <= to && to - at <= sizeof zero && write(zero, to - at);
    }
};
constexpr const char *Owner = "NX2 BreRun resource image 1\n";
const char *Root = "/.brerun-resource-cache-v1";

bool recognized_slot(const string &path) { return kind(path) == Kind::dir && read_text(path + "/owner") == Owner; }
bool cache_entries(const string &path, vector<string> &names) {
    if (!children(path, names)) return false;
    if (names.empty()) return true;
    if (!recognized_slot(path)) return false;
    for (const auto &name : names) {
        if (name == "romfs.bin" && kind(path + "/" + name) == Kind::dir) {
            vector<string> parts;
            if (!children(path + "/" + name, parts)) return false;
            for (const auto &part : parts) {
                if (part.size() != 2 || part[0] < '0' || part[0] > '6' || part[1] < '0' || part[1] > '9' ||
                    part > "63" || kind(path + "/" + name + "/" + part) != Kind::file)
                    return false;
            }
        } else if ((name != "owner" && name != "ready" && name != "romfs.bin") ||
                   kind(path + "/" + name) != Kind::file)
            return false;
    }
    return true;
}

bool clear_slot(const string &path) {
    if (kind(path) == Kind::missing) return true;
    vector<string> names;
    if (!cache_entries(path, names)) return false;
    if (names.empty()) return !rmdir(path.c_str());
    // Leave the owner marker until last so cleanup can resume after interruption.
    for (const auto &name : names)
        if (name != "owner" && !remove_owned(path + "/" + name)) return false;
    return !unlink((path + "/owner").c_str()) && !rmdir(path.c_str());
}

bool known_cache_location(const string &path) {
    if (kind(path) == Kind::missing || recognized_slot(path)) return true;
    vector<string> names;
    return children(path, names) && names.empty();
}

bool sync_cache_directory(const string &path) {
#ifdef __SWITCH__
    (void)path;
    return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
#else
    const int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (fd < 0) return false;
    const bool ok = !fsync(fd);
    return !close(fd) && ok;
#endif
}

bool commit_cache_slot(const string &root, const string &slot) {
#ifdef __SWITCH__
    (void)slot;  // A single commit covers the directories on this device.
#else
    const string image = slot + "/romfs.bin";
    if ((kind(image) == Kind::dir && !sync_cache_directory(image)) || !sync_cache_directory(slot)) return false;
#endif
    return sync_cache_directory(root);
}
// A null destination streams the same deterministic layout into SHA-256 without writing files.
bool resource_layout(const Tree &tree, vector<IzResourceNode> &nodes, vector<const Entry *> &sources,
                     IzRomfsLayout &layout) {
    std::map<string, unsigned> idx;
    nodes = {{"", 0, true, 0, 0}};
    sources.push_back(nullptr);
    for (const auto &[path, node] : tree.nodes) {
        auto sep = path.rfind('/');
        unsigned parent = 0;
        if (sep != string::npos) {
            auto iter = idx.find(path.substr(0, sep));
            if (iter == idx.end()) return false;
            parent = iter->second;
        }
        idx.emplace(path, nodes.size());
        const char *leaf = path.c_str() + (sep == string::npos ? 0 : sep + 1);
        nodes.push_back({leaf, parent, node.dir, node.size, 0});
        sources.push_back(&node);
    }
    return iz_romfs_layout(nodes.data(), nodes.size(), &layout);
}

bool compose(Inputs &in, const string *slot, string &digest) {
    auto &w = in.w;
    vector<IzResourceNode> nodes;
    vector<const Entry *> sources;
    IzRomfsLayout layout{};
    if (!resource_layout(in.tree, nodes, sources, layout))
        return w.fail("The resource tree exceeds the image builder's limits.");
    std::unique_ptr<unsigned char, decltype(&std::free)> tables(layout.tables, std::free);
    if (layout.size > Chunk * 64) return w.fail("The prepared image would require more than 64 FAT32 parts.");
    if (slot && iz_romfs_free(slot->c_str()) < layout.size + 1024 * 1024)
        return w.fail("Not enough free microSD space for the prepared image.");
    auto path = slot ? *slot + "/romfs.bin" : string();
    Output out{path, layout.size > Chunk, w};
    if (slot && out.split && mkdir(path.c_str(), 0777)) return false;
    if (!out.write(layout.header, sizeof layout.header)) return false;
    for (size_t i = 1; i < nodes.size(); ++i) {
        auto &node = nodes[i];
        if (node.directory) continue;
        auto &source = *sources[i];
        Image loose;
        if (source.image < 0 && (!loose.open(source.source) || loose.size != node.size)) return false;
        auto read = [&](uint64_t at, size_t count) {
            if (source.image < 0) return loose.read(at,w.buf.data(),count);
            SourceImage &image=in.images[source.image];
            return in.sealed ? image.read(at,w.buf.data(),count) : image.payload(w,at,w.buf.data(),count);
        };
        if (!out.pad(node.offset)) return false;
        for (uint64_t at = 0; at < node.size;) {
            size_t take = std::min<uint64_t>(node.size - at, w.buf.size());
            if (!w.running() || !read(source.at + at, take) || !out.write(w.buf.data(), take))
                return false;
            at += take;
        }
    }
    if (!out.pad(layout.tables_at) || !out.write(layout.tables, layout.size - layout.tables_at) ||
        !out.finish_part() || out.at != layout.size)
        return false;
    digest = out.digest.finish();
    return !digest.empty() && in.seal();
}
string cache_receipt(const string &slot) {
    if (!recognized_slot(slot)) return {};
    const string ready = read_text(slot + "/ready");
    return ready.size() == 130 && ready[64] == '\n' && ready.back() == '\n' ? ready : string();
}

bool image_matches(const string &slot, const string &digest, Work &w) {
    Image image;
    return image.open(slot + "/romfs.bin") && image.hash(w) == digest;
}

bool verified(const string &slot, Inputs &in, string *hash = nullptr) {
    const string ready = cache_receipt(slot);
    if (ready.empty() || in.failed) return false;
    // Never trust a receipt alone. Reconstruct the expected output from this
    // snapshot of the effective tree, then read the candidate independently.
    if (in.expected.empty() && !compose(in,nullptr,in.expected)) {
        in.failed=true;
        return false;
    }
    if (ready.compare(0,64,in.key) || ready.compare(65,64,in.expected) ||
        !image_matches(slot,in.expected,in.w)) return false;
    if (hash) *hash=in.expected;
    return true;
}

bool current_image(const char *home, const char *borrowed, const char *data, string &slot,
                   string *hash = nullptr) {
    if (!home || !data) return false;
    const string root = string(data) + Root;
    if (kind(root) != Kind::dir) return false;
    slot = root + "/active";
    const string previous = root + "/previous";
    if (!recognized_slot(slot) && !recognized_slot(previous)) return false;
    Work w{nullptr, nullptr, nullptr, nullptr, 0};
    Inputs in{w};
    if (!in.load(home, borrowed, data)) return false;
    if (verified(slot, in, hash)) return true;
    slot = previous;
    return verified(slot, in, hash);
}

bool game_data_for_slot(const char *value, string &data) {
    if (!value) return false;
    string slot(value);
    const auto suffix = slot.rfind('/');
    if (suffix == string::npos || !iz_layered_slot_number(slot.c_str() + suffix + 1)) return false;
    if (suffix < 6 || slot.compare(suffix - 6, 6, "/saves")) return false;
    data = slot.substr(0, suffix - 6);
    const auto slash = data.rfind('/');
    if (slash == string::npos) return false;
    const string parent = data.substr(0, slash), leaf = data.substr(slash + 1);
    uint64_t id;
    if (parent != KAIHEN_APP_ROOT "/contents" && parent != IZ2S_APP_ROOT "/contents") return false;
    if (!parse_id(fold(leaf), id) || !id || (id & 0xfff)) return false;
    // Do not traverse redirected directories on host-backed filesystems.
    for (size_t i = 6; i < data.size(); ++i)
        if (data[i] == '/' && kind(data.substr(0, i)) != Kind::dir) return false;
    return kind(data) == Kind::dir;
}
} // namespace

#include "direct_view.inc"

bool iz_prepare_romfs(const char *home, const char *borrowed, const char *data, IzPrepareStop stop,
                      IzPrepareNote note, void *user, char *error, size_t room) {
    if (error && room) *error = 0;
    Work w{stop, note, user, error, room};
    if (!home || !*home || !data || !*data || kind(data) != Kind::dir)
        return w.fail("Prepare this game on microSD first.");
    string root = string(data) + Root, active = root + "/active", pending = root + "/pending",
           old = root + "/previous";
    const bool new_root = kind(root) == Kind::missing;
    if (!ensure(root) || (new_root && !sync_cache_directory(data)))
        return w.fail("Could not open the resource cache directory.");
    if (!known_cache_location(active) || !known_cache_location(old))
        return w.fail("The resource cache location is occupied.");
    string key;
    bool reuse_pending;
    {
        Inputs in{w};
        w.status("Checking the base image, update and saved mod sets");
        if (!in.load(home, borrowed, data) || !w.running()) return false;
        if (verified(active, in)) {
            if (kind(old) == Kind::missing && kind(pending) == Kind::missing) return true;
            if (!commit_cache_slot(root, active) || !clear_slot(pending) || !clear_slot(old))
                return w.fail("Could not finish the previous cache update.");
            return true;
        }
        if (verified(old, in)) return true;
        vector<string> pending_entries;
        reuse_pending = cache_entries(pending, pending_entries) && verified(pending, in);
        if (!w.running() || in.failed) return w.fail("Could not verify the source resources.");
        if (!reuse_pending) {
            if (recognized_slot(pending) && !clear_slot(pending))
                return w.fail("The partial cache contains unrecognized files. Review the cache directory.");
            if (!ensure(pending)) return w.fail("Could not create a temporary resource cache.");
            iz_romfs_checkpoint("owner-directory");
            const OwnerMarker marker = resume_owner_marker(pending, Owner);
            if (marker == OwnerMarker::foreign)
                return w.fail("The partial cache contains unrecognized files. Review the cache directory.");
            if (marker != OwnerMarker::complete)
                return w.fail("Could not create a temporary resource cache.");
            w.status("Writing the combined RomFS");
            string digest;
            if (!compose(in, &pending, digest) || !create_text(pending + "/ready", in.key + "\n" + digest + "\n")) {
                clear_slot(pending);
                return w.fail("Could not write the full image.");
            }
        }
        key=in.key;
    }
    // Reject edits made during the copy. Reopening also detects renamed or replaced input files.
    Inputs fresh{w};
    w.status("Checking for source changes");
    if (!fresh.load(home, borrowed, data) || !compose(fresh,nullptr,fresh.expected) ||
        fresh.key != key || !w.running()) {
        if (!reuse_pending) clear_slot(pending);
        return w.fail("Resources changed while preparing the image. Retry preparation.");
    }
    w.status("Verifying the written image");
    if (!verified(pending, fresh) || !w.running()) {
        if (!reuse_pending) clear_slot(pending);
        return w.fail("The written image differs from the current resources.");
    }
    if (!commit_cache_slot(root, pending)) return w.fail("Could not commit the prepared resource image.");
    if (kind(active) != Kind::missing) {
        const string ready = cache_receipt(old);
        // The parked image may describe a different mod order. Its receipt is
        // sufficient to keep it on disk. Selecting it for launch verifies all inputs.
        const bool keep_old = !ready.empty() && image_matches(old, ready.substr(65, 64), w);
        if (!w.running() || !(keep_old ? clear_slot(active) : clear_slot(old) && move_new(active, old)) ||
            !sync_cache_directory(root))
            return w.fail("Could not park the previous prepared image.");
    }
    iz_romfs_checkpoint("old-parked");
    if (!move_new(pending, active)) {
        if (recognized_slot(old) && move_new(old, active)) sync_cache_directory(root);
        return w.fail("Could not publish the prepared image.");
    }
    iz_romfs_checkpoint("published");
    if (!sync_cache_directory(root)) return w.fail("Could not commit the prepared resource image.");
    if (!clear_slot(old)) return w.fail("Image prepared. Open preparation again to reclaim the previous image.");
    return true;
}

bool iz_prepared_romfs_plan(IzRomfsPaths *plan, uint64_t attempt, bool confirmed_paths, bool whole, bool skip_mods,
                            const char *home, const char *borrowed, const char *data) {
    if (!plan || !confirmed_paths || !whole || skip_mods || !home || !data) return false;
    string slot;
    if (!current_image(home, borrowed, data, slot)) return false;
    iz_paths_init(plan, attempt);
    iz_paths_image(plan, (slot + "/romfs.bin").c_str(), nullptr, true);
    if (!plan->fallback) return true;
    iz_paths_init(plan, attempt);
    return false;
}

bool iz_prepared_stock_lookup(const char *home, const char *borrowed, const char *data, const char *save_slot,
                              bool *previous, char digest[65]) {
    string derived, slot, hash;
    if (!data || !previous || !digest || !game_data_for_slot(save_slot, derived) || derived != data ||
        !current_image(home, borrowed, data, slot, &hash))
        return false;
    *previous = slot == derived + Root + "/previous";
    std::memcpy(digest, hash.c_str(), 65);
    return true;
}
bool iz_prepared_stock_space(const char *data) {
    // The image already occupies all its clusters. Reserve four allocation units
    // for the journal, new title directory and filesystem metadata.
    struct statvfs space{};
    if (!data || statvfs(data, &space)) return false;
    uint64_t block = space.f_frsize ? space.f_frsize : space.f_bsize;
    return block && block <= UINT64_MAX / 4 && iz_romfs_free(data) >= 4 * block;
}
bool iz_prepared_stock_move(const char *save_slot, bool previous, const char *digest, const char *title,
                            bool returning) {
    string data;
    if (!digest || std::strlen(digest) != 64 || std::strspn(digest, "0123456789abcdef") != 64 ||
        !game_data_for_slot(save_slot, data) || !title)
        return false;
    const string target(title), title_root = "sdmc:/kaihen/contents/";
    uint64_t id;
    if (target.compare(0, title_root.size(), title_root) || !parse_id(target.substr(title_root.size()), id) ||
        !id || (id & 0xfff) || kind("sdmc:/kaihen") != Kind::dir || kind("sdmc:/kaihen/contents") != Kind::dir)
        return false;
    Kind title_kind = kind(target);
    if (returning && title_kind == Kind::missing) return true;
    if (title_kind != Kind::dir) return false;
    string staged = target + "/romfs.bin";
    if (returning && kind(staged) == Kind::missing) return true;
    string root = data + Root, slot = root + (previous ? "/previous" : "/active");
    if (kind(root) != Kind::dir || !recognized_slot(slot)) return false;
    const auto ready = read_text(slot + "/ready");
    if (ready.size() != 130 || ready[64] != '\n' || ready.back() != '\n' || ready.substr(65, 64) != digest)
        return false;
    const string cache = slot + "/romfs.bin";
    const string &from = returning ? staged : cache, &to = returning ? cache : staged;
    Work w{nullptr, nullptr, nullptr, nullptr, 0};
    Image image;
    if (kind(to) != Kind::missing || !image.open(from) || image.hash(w) != digest) return false;
    // Close FAT file handles before renaming their parent directory or the file itself.
    if (image.f) {
        if (std::fclose(image.f)) {
            image.f = nullptr;
            return false;
        }
        image.f = nullptr;
    }
    if (!move_new(from, to)) return false;
    iz_romfs_checkpoint(returning ? "stock-returned" : "stock-staged");
    return true;
}
