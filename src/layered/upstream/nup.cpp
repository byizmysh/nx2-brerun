// SPDX-License-Identifier: GPL-2.0-or-later

#include "nup.h"
#include "../../nup_edition.h"
#include "../../nup_limits.h"
#define STBI_NO_DDS
#define STBI_NO_PVR
#define STBI_NO_PKM
#define STBI_NO_QOI
#define STBI_NO_EXT
#include "stb_image.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

// The rules for a container kept in parts: the game loader's own header, so that both know the
// same game by the same rules. It is C, every function static, and it keeps large tables of its
// own: this is the one file that takes it in, and one thread at a time is let into it. Not all
// of what it has is used here.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
extern "C" {
#include "nupparts.h"
#include "nup_title.h"
}
#pragma GCC diagnostic pop

namespace Nup {

const int kMostParts = NUP_PARTS_MAX;

namespace {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

std::mutex g_parts_mutex;
NupPart g_parts[NUP_PARTS_MAX]; // (what the header fills: too much for a stack)

u16 Rd16(const u8* p) {
    return static_cast<u16>(p[0] | p[1] << 8);
}
u32 Rd32(const u8* p) {
    return static_cast<u32>(p[0]) | static_cast<u32>(p[1]) << 8 | static_cast<u32>(p[2]) << 16 |
           static_cast<u32>(p[3]) << 24;
}
u64 Rd64(const u8* p) {
    return static_cast<u64>(Rd32(p)) | static_cast<u64>(Rd32(p + 4)) << 32;
}

// Keep only the exclusive ends. A table of complete file names for every
// part was expensive on split containers and required a linear scan per read.
class Bytes {
public:
    explicit Bytes(const std::vector<Part>& from) : parts{from} {
        if (parts.size() <= 1) return;
        ends.reserve(parts.size());
        for (const Part& part : parts) {
            if (!part.size || part.size > UINT64_MAX - size) return;
            size += part.size;
            ends.push_back(size);
        }
    }
    ~Bytes() { if (f) std::fclose(f); }
    Bytes(const Bytes&) = delete;
    Bytes& operator=(const Bytes&) = delete;

    bool Open() {
        return !parts.empty() && (parts.size() == 1 || ends.size() == parts.size()) && Open(0);
    }

    bool ReadAt(u64 at, void* to, std::size_t n) {
        if (parts.empty() || (n && !to) || n > UINT64_MAX - at) return false;
        // A whole-file metadata probe may not know the length yet.
        const u64 limit = parts.size() == 1 ? parts.front().size : size;
        if (limit && (at > limit || n > limit - at)) return false;
        if (!n) return true;
        if (parts.size() == 1) return ReadPart(at, to, n);
        u8* p = static_cast<u8*>(to);
        auto k = static_cast<std::size_t>(std::upper_bound(ends.begin(), ends.end(), at) - ends.begin());
        while (n) {
            if (k >= ends.size() || !Open(k)) return false;
            const auto take = static_cast<std::size_t>(std::min<u64>(n, ends[k] - at));
            if (!take || !ReadPart(at - (k ? ends[k-1] : 0), p, take)) return false;
            p += take;
            at += take;
            n -= take;
            ++k;
        }
        return true;
    }

private:
    bool ReadPart(u64 at, void* to, std::size_t n) {
        if (!f || at > INT64_MAX || n > INT64_MAX - at) return false;
        if (at != position) {
#if defined(_WIN32) && !defined(__CYGWIN__)
            const int rc = _fseeki64(f, static_cast<long long>(at), SEEK_SET);
#else
            const int rc = fseeko(f, static_cast<off_t>(at), SEEK_SET);
#endif
            if (rc) { position = UINT64_MAX; return false; }
        }
        if (std::fread(to, 1, n, f) != n || std::ferror(f)) {
            position = UINT64_MAX;
            return false;
        }
        position = at + n;
        return true;
    }

    bool Open(std::size_t k) {
        if (f && k == open_part) return true;
        if (f) std::fclose(f);
        f = std::fopen(parts[k].path.c_str(), "rb");
        position = 0;
        open_part = k;
        return f != nullptr;
    }
    const std::vector<Part>& parts;
    std::vector<u64> ends;
    std::FILE* f{};
    std::size_t open_part{};
    u64 size{}, position{};
};

// The facts of a package, in their order. A container numbers them from 0 or from 1 (two
// versions of the tool that makes them): which, is told by where an NPDM is.
enum Fact { kNpdm, kNacp, kIcon, kDisplayVersion, kTitle, kPublisher };

struct Package {
    u64 title{};
    u32 version{};
    int kind{};
    bool has_romfs{};
    u64 meta_at{};
    u32 meta_size{};
    std::map<int, std::vector<u8>> meta; // By the number the container gives each.
};

std::string Text(const std::vector<u8>& v) {
    std::size_t n = 0;
    while (n < v.size() && v[n] != 0) {
        ++n;
    }
    return std::string{reinterpret_cast<const char*>(v.data()), n};
}

void ReadLangEntries(const u8* entries, std::size_t count, std::string& title,
                     std::string& publisher) {
    for (std::size_t lang = 0; lang < count && title.empty(); ++lang) {
        const u8* entry = entries + lang * 0x300;
        const std::size_t tl = strnlen(reinterpret_cast<const char*>(entry), 0x200);
        if (tl != 0) {
            title.assign(reinterpret_cast<const char*>(entry), tl);
            const std::size_t pl = strnlen(reinterpret_cast<const char*>(entry + 0x200), 0x100);
            publisher.assign(reinterpret_cast<const char*>(entry + 0x200), pl);
        }
    }
}

} // namespace

/// A NACP's own title and publisher (the first language that has one) and display version:
/// for a container that gives the NACP and not the texts.
void FromNacp(const std::vector<u8>& nacp, std::string& title, std::string& publisher,
              std::string& version) {
    if (nacp.size() < 0x3070) {
        return;
    }
    constexpr std::size_t kLangEntrySize = 0x300;
    constexpr std::size_t kFormat0Entries = 16;
    constexpr std::size_t kFormat1Entries = 32;
    constexpr std::size_t kMaxCompressedSize = 0x2FFE;
    constexpr std::size_t kTitlesDataFormatOffset = 0x3215;

    const u8 format = nacp.size() > kTitlesDataFormatOffset ? nacp[kTitlesDataFormatOffset] : 0;
    if (title.empty()) {
        if (format == 0) {
            ReadLangEntries(nacp.data(), kFormat0Entries, title, publisher);
        } else if (format == 1) {
            // Horizon OS 21.0.0+ compressed NacpLanguageEntryData: u16 size at 0x0000 followed
            // by raw DEFLATE (wbits = -15) at 0x0002 expanding to NacpLanguageEntry[32].
            const u16 compressed_size = Rd16(nacp.data());
            if (compressed_size > 0 && compressed_size <= kMaxCompressedSize) {
                std::vector<u8> raw(kFormat1Entries * kLangEntrySize, 0);
                const int decoded = stbi_zlib_decode_noheader_buffer(
                    reinterpret_cast<char*>(raw.data()), static_cast<int>(raw.size()),
                    reinterpret_cast<const char*>(nacp.data() + 2),
                    static_cast<int>(compressed_size));
                if (decoded >= static_cast<int>(kLangEntrySize) &&
                    decoded <= static_cast<int>(raw.size())) {
                    ReadLangEntries(raw.data(), static_cast<std::size_t>(decoded) / kLangEntrySize,
                                    title, publisher);
                }
            }
        }
    }
    if (version.empty()) {
        const std::size_t vl = strnlen(reinterpret_cast<const char*>(nacp.data() + 0x3060), 0x10);
        version.assign(reinterpret_cast<const char*>(nacp.data() + 0x3060), vl);
    }
}

int Entry(const std::string& dir, const std::string& name, bool is_folder, Found& out) {
    out = Found{};
    std::lock_guard lock{g_parts_mutex};
    const int n = nup_parts_entry(dir.c_str(), name.c_str(), is_folder ? 1 : 0, g_parts, NUP_PARTS_MAX);
    if (n <= 0) {
        return n;
    }
    for (int k = 0; k < n; ++k) {
        out.parts.push_back({g_parts[k].path, g_parts[k].size});
    }
    out.size = nup_parts_size(g_parts, n);
    // (a part's path is the header's own making: a folder, a slash, a name)
    const std::string& first = out.parts[0].path;
    const std::size_t slash = first.rfind('/');
    const std::string folder = first.substr(0, slash), file = first.substr(slash + 1);
    NupPartName as;
    const bool part = nup_part_name(file.c_str(), &as) != 0;
    if (part && as.kind == NUP_PART_BARE) {
        out.nameless = true;
        out.given = folder;
        out.name = folder.substr(folder.find_last_of("/:") + 1);
    } else {
        out.given = first;
        // (a whole file's name may look like a part's, "Some.Name.8.nup": what it has in common
        // with other parts is only asked of a file that has them)
        out.name = n > 1 && part ? as.stem : file;
    }
    out.called_nup = nup_name_is_nup(out.name.c_str()) || (!out.nameless && nup_name_is_nup(file.c_str()));
    if (nup_name_is_nup(out.name.c_str())) {
        out.name.resize(out.name.size() - 4);
    }
    return n;
}

bool NamelessPart(const std::string& name) {
    NupPartName as;
    return nup_part_name(name.c_str(), &as) != 0 && as.kind == NUP_PART_BARE;
}

bool Read(const std::string& path, Info& out, std::string& error) {
    return Read(std::vector<Part>{{path, 0}}, out, error);
}

std::string DigestHex(const std::uint8_t digest[32]) {
    constexpr char hex[] = "0123456789abcdef";
    std::string value(64, '0');
    for (unsigned i = 0; i < 32; ++i) {
        value[i * 2] = hex[digest[i] >> 4];
        value[i * 2 + 1] = hex[digest[i] & 15];
    }
    return value;
}

bool Read(const std::vector<Part>& parts, Info& out, std::string& error) {
    out = Info{};
    Bytes f{parts};
    if (!f.Open()) {
        error = "the file can't be opened";
        return false;
    }

    u8 head[0x80];
    if (!f.ReadAt(0, head, sizeof head) || std::memcmp(head, "NUP\x01", 4) != 0) {
        error = "not a NUP container";
        return false;
    }
    out.container = true;
    out.index_digest = DigestHex(head + 24);
    const u64 toc_at = Rd64(head + 8), toc_size = Rd64(head + 16);
    const u32 count = Rd32(head + 0x48);
    if (count == 0 || count > NUP_PACKAGE_LIMIT || toc_size < 0x30 + count * 0x40ull) {
        error = "its table of contents isn't one this reads";
        return false;
    }
    std::vector<u8> toc(0x30 + count * 0x40);
    if (!f.ReadAt(toc_at, toc.data(), toc.size()) || std::memcmp(toc.data(), "TOC\x01", 4) != 0) {
        error = "its table of contents isn't one this reads";
        return false;
    }
    std::vector<Package> packages(count);
    int first_fact = -1;
    for (u32 k = 0; k < count; ++k) {
        const u8* p = toc.data() + 0x30 + k * 0x40;
        Package& pk = packages[k];
        pk.title = Rd64(p);
        pk.version = Rd32(p + 0x14);
        pk.kind = p[0x18];
        pk.has_romfs = Rd32(p + 0x10) != UINT32_MAX;
        pk.meta_at = Rd64(p + 0x20);
        pk.meta_size = Rd32(p + 0x28);
    }
    BrNupIdentity identity{};
    BrNupEdition pair{};
    for (const Package& pk : packages) {
        if (pk.kind == 0 && !br_nup_record(&identity, &pair, pk.title, pk.meta_at, pk.meta_size)) {
            error = BR_NUP_AMBIGUOUS;
            return false;
        }
    }
    if (!br_nup_confirm(&pair, Rd64(head + 56), Rd64(head + 64),
            [](void* c, uint64_t at, void* dst, size_t n) { return static_cast<Bytes*>(c)->ReadAt(at, dst, n); }, &f)) {
        error = BR_NUP_AMBIGUOUS;
        return false;
    }
    for (const Package& pk : packages) {
        if (pk.kind == 1 && !br_nup_update_owner(&identity, pk.title)) {
            error = BR_NUP_AMBIGUOUS;
            return false;
        }
    }
    for (Package& pk : packages) {
        if (pk.kind > 1 || (pk.kind == 1 && !br_nup_update(&identity, pk.title))) continue;
        if (pk.meta_size == 0 || pk.meta_size > (8u << 20)) {
            continue; // (no facts, or a block too large to be one)
        }
        std::vector<u8> block(pk.meta_size);
        if (!f.ReadAt(pk.meta_at, block.data(), block.size())) {
            continue;
        }
        for (std::size_t at = 0; at + 8 <= block.size();) {
            const int kind = Rd16(block.data() + at);
            const u32 size = Rd32(block.data() + at + 4);
            if (at + 8 + size > block.size()) {
                break;
            }
            pk.meta[kind].assign(block.begin() + at + 8, block.begin() + at + 8 + size);
            if (first_fact < 0 && size >= 4 && std::memcmp(block.data() + at + 8, "META", 4) == 0) {
                first_fact = kind;
            }
            at += 8 + size;
        }
    }
    if (first_fact < 0) {
        first_fact = 0;
    }
    const auto fact = [&](const Package& pk, Fact which) -> const std::vector<u8>* {
        const auto it = pk.meta.find(first_fact + which);
        return it == pk.meta.end() || it->second.empty() ? nullptr : &it->second;
    };

    const Package* game = nullptr;
    const Package* update = nullptr;
    const u64 base_title = identity.update_only ? 0 : identity.title;
    u64 update_title = 0;
    u32 update_title_ver = 0;
    out.packages = static_cast<int>(count);
    for (const Package& pk : packages) {
        if (pk.kind == 0) {
            if (!game || br_nup_before(0, game->title, game->version, 0, pk.title, pk.version)) game = &pk;
        } else if (pk.kind == 1 && br_nup_update(&identity, pk.title)) {
            ++out.updates;
            if (!update || pk.version > update->version) {
                update = &pk;
            }
            if (pk.title != 0 && (!update_title || pk.version >= update_title_ver)) {
                update_title = pk.title;
                update_title_ver = pk.version;
            }
        }
    }
    if (!game && !update) {
        error = "it has no game in it (only added content)";
        return false;
    }
    const Package* newest = update ? update : game;
    const Package* base = game ? game : update;
    u64 npdm_pid = 0;
    if (base_title == 0 && update_title == 0) {
        for (const Package* pk : {newest, base}) {
            if (const auto* npdm = fact(*pk, kNpdm)) {
                npdm_pid = nx2_npdm_program_id(npdm->data(), npdm->size());
                if (npdm_pid != 0) {
                    break;
                }
            }
        }
    }
    // (an update's title id is the game's with 0x800 added: the game's is what a game is known by)
    out.title_id = nx2_resolve_title_id(base_title, update_title, npdm_pid);
    for (const Package& pk : packages)
        if (pk.kind == 2 && pk.has_romfs && br_nup_addon(out.title_id, pk.title)) ++out.addons;
    out.version = newest->version;
    for (const Package* pk : {newest, base}) {
        if (out.display_version.empty()) {
            if (const auto* v = fact(*pk, kDisplayVersion)) {
                out.display_version = Text(*v);
            }
        }
        if (out.title.empty()) {
            if (const auto* v = fact(*pk, kTitle)) {
                out.title = Text(*v);
            }
        }
        if (out.publisher.empty()) {
            if (const auto* v = fact(*pk, kPublisher)) {
                out.publisher = Text(*v);
            }
        }
        if (out.icon.empty()) {
            if (const auto* v = fact(*pk, kIcon); v && v->size() > 4 && (*v)[0] == 0xFF && (*v)[1] == 0xD8) {
                out.icon = *v;
            }
        }
        if (const auto* nacp = fact(*pk, kNacp)) {
            FromNacp(*nacp, out.title, out.publisher, out.display_version);
            if (out.nacp.empty()) {
                out.nacp = *nacp;
            }
        }
    }
    return true;
}

struct Reader::Impl {
    std::vector<Part> parts;
    Bytes bytes{parts};
    bool open{};
};

Reader::Reader(std::vector<Part> parts) : impl{new Impl{std::move(parts)}} {
    impl->open = impl->bytes.Open();
}

Reader::~Reader() {
    delete impl;
}

std::uint64_t Reader::Size() const {
    uint64_t size = 0;
    for (const Part& part : impl->parts) {
        if (part.size > UINT64_MAX - size) return 0;
        size += part.size;
    }
    return size;
}

bool Reader::ReadAt(std::uint64_t at, void* to, std::size_t size) {
    return impl->open && impl->bytes.ReadAt(at, to, size);
}

} // namespace Nup
