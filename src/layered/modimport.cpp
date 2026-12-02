// SPDX-License-Identifier: GPL-2.0-or-later
#include "modimport.h"
#include <minizip/unzip.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <set>
#include <string>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <vector>
#if defined(__linux__)
#include <sys/syscall.h>
#include <linux/fs.h>
#endif

namespace {
constexpr uint64_t MiB = 1024 * 1024, MaxSize = 512 * MiB;
constexpr size_t MaxCount = 4096;
constexpr char Receipt[] = "/.brerun-resource-id";
constexpr char Work[] = "/.brerun-mod-import";
std::vector<std::string> inbox;
struct Entry {
    std::string path;
    bool dir;
    uint64_t size;
    unsigned long crc;
};
struct Zip {
    unzFile handle;
    explicit Zip(const std::string &name) : handle(unzOpen64(name.c_str())) {}
    ~Zip() { if (handle) unzClose(handle); }
};
struct Error {
    char *text; size_t room;
    bool fail(const char *message) const { if (text && room) std::snprintf(text, room, "%s", message); return false; }
};
std::string fold(std::string name) {
    for (char &c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return name;
}
bool utf8(const std::string &s) {
    const auto *p = reinterpret_cast<const unsigned char *>(s.data());
    for (size_t i = 0; i < s.size();) {
        unsigned c = p[i++];
        if (c < 0x80) continue;
        unsigned n = c >= 0xf0 && c <= 0xf4 ? 3 : c >= 0xe0 && c <= 0xef ? 2 : c >= 0xc2 && c <= 0xdf ? 1 : 0;
        if (!n || n > s.size() - i || (c == 0xe0 && p[i] < 0xa0) || (c == 0xed && p[i] >= 0xa0) ||
            (c == 0xf0 && p[i] < 0x90) || (c == 0xf4 && p[i] >= 0x90)) return false;
        while (n--) if ((p[i++] & 0xc0) != 0x80) return false;
    }
    return true;
}
bool component(const std::string &s) {
    if (s.empty() || s.size() > 200 || s.front() == '.' || s.back() == ' ' || s.back() == '.' ||
        s.find_first_of("\\/:*?\"<>|") != std::string::npos || !utf8(s)) return false;
    for (unsigned char c : s) if (c < 32 || c == 127) return false;
    const auto base = fold(s.substr(0, s.find('.')));
    return base != "con" && base != "nul" && base != "prn" && base != "aux" &&
        !(base.size() == 4 && (base.substr(0, 3) == "com" || base.substr(0, 3) == "lpt") &&
          base[3] >= '0' && base[3] <= '9');
}
bool zip_name(const std::string &n) {
    return n.size() > 4 && n.size() < sizeof(IzModArchive::name) && component(n) &&
        component(n.substr(0, n.size()-4)) && fold(n.substr(n.size()-4)) == ".zip";
}
bool safe_path(const std::string &s) {
    if (s.empty() || s.size() > 360) return false;
    size_t i = 0; unsigned depth = 0;
    for (;;) {
        const size_t j = s.find('/', i);
        const auto part = s.substr(i, j-i);
        if (!component(part) || ++depth > 16) return false;
        const auto low = fold(part);
        if (low == "code" || low == "exefs" || low == "exefs_patches" || low == "kip_patches" ||
            low == "atmosphere" || low == "kaihen" || low == "nx2.ini") return false;
        const size_t dot = low.rfind('.');
        static const std::set<std::string> code = {".nso",".nro",".nrr",".npdm",".kip",".kip1",".ips",".ips32",
            ".pchtxt",".xdelta",".bps",".exe",".dll",".so",".elf",".dylib",".lua",".luac",".js",".wasm",".py",".sh"};
        if (dot != std::string::npos && code.count(low.substr(dot))) return false;
        if (j == std::string::npos) return true;
        i = j+1;
    }
}
enum class Kind { missing, dir, file, other, error };
Kind kind(const std::string &path) {
    struct stat s{};
    if (lstat(path.c_str(), &s)) return errno == ENOENT ? Kind::missing : Kind::error;
    return S_ISDIR(s.st_mode) ? Kind::dir : S_ISREG(s.st_mode) ? Kind::file : Kind::other;
}
bool ensure(const std::string &p) { return !mkdir(p.c_str(), 0777) || (errno == EEXIST && kind(p) == Kind::dir); }
bool move_new(const std::string &from, const std::string &to) {
#if defined(__linux__) && defined(SYS_renameat2)
    if (!syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE)) return true;
    if (errno != ENOSYS && errno != EINVAL) return false;
#endif
    return kind(to) == Kind::missing && !rename(from.c_str(), to.c_str());
}
bool write_all(int fd, const void *buf, size_t size) {
    const auto *p = static_cast<const unsigned char *>(buf);
    while (size) {
        const auto written = write(fd, p, size);
        if (written <= 0) return false;
        p += written; size -= static_cast<size_t>(written);
    }
    return true;
}
bool create_text(const std::string &path, const std::string &s) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return false;
    const bool ok = write_all(fd, s.data(), s.size()) && !fsync(fd);
    return !close(fd) && ok;
}
std::string read_text(const std::string &path) {
    if (kind(path) != Kind::file) return {};
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    char bytes[256];
    const auto n = std::fread(bytes, 1, sizeof bytes, f);
    const bool ok = n < sizeof bytes && !std::ferror(f);
    std::fclose(f);
    return ok ? std::string(bytes,n) : std::string();
}
std::string hex(uint64_t value) {
    char bytes[17];
    std::snprintf(bytes, sizeof bytes, "%016llx", static_cast<unsigned long long>(value));
    return bytes;
}
bool parse_id(const std::string &s, uint64_t &id) {
    if (s.size() != 16) return false;
    id = 0;
    for (char c : s) {
        unsigned digit = c >= '0' && c <= '9' ? c-'0' : c >= 'a' && c <= 'f' ? c-'a'+10 : 16;
        if (digit > 15) return false;
        id = (id << 4) + digit;
    }
    return true;
}
uint64_t receipt(const std::string &dir) {
    const auto s = read_text(dir + Receipt);
    uint64_t id;
    return parse_id(s, id) ? id : 0;
}
bool remove_owned(const std::string &root, unsigned depth=0) {
    const Kind k = kind(root);
    if (k == Kind::missing) return true;
    if (k == Kind::error || depth > 20) return false;
    if (k != Kind::dir) return !unlink(root.c_str()); // Links are leaves.
    DIR *d = opendir(root.c_str());
    if (!d) return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        const dirent *entry = readdir(d);
        if (!entry) { ok = !errno; break; }
        const std::string name(entry->d_name);
        if (name != "." && name != ".." && !remove_owned(root + "/" + name, depth+1)) { ok = false; break; }
    }
    if (closedir(d)) ok = false;
    return ok && !rmdir(root.c_str());
}
void checkpoint(const char *step);
#ifdef IZ_MODIMPORT_TEST
extern "C" void iz_modimport_checkpoint(const char *);
void checkpoint(const char *step) { iz_modimport_checkpoint(step); }
#else
void checkpoint(const char *) {}
#endif
bool recover(const std::string &data, Error err) {
    const auto work = data + Work;
    if (kind(work) == Kind::missing) return true;
    if (kind(work) != Kind::dir) return err.fail("The import work folder has an unexpected type.");
    const auto journal = work + "/transaction";
    if (kind(journal) == Kind::missing) {
        const auto part = work + "/transaction.tmp";
        if (kind(part) == Kind::file && unlink(part.c_str())) return err.fail("Could not clear the incomplete import record.");
        return !rmdir(work.c_str()) || err.fail("Unexpected files in the import work folder. They were preserved.");
    }
    const auto record = read_text(journal);
    const std::string magic = "BreRun RomFS import 1\n";
    uint64_t id = 0, prior = 0;
    const auto start = magic.size(), after = start + 34;
    if (record.size() <= after+1 || record.compare(0,start,magic) || record[start+16] != ' ' ||
        record[after-1] != '\n' || record.back() != '\n' || !parse_id(record.substr(start,16),id) || !id ||
        !parse_id(record.substr(start+17,16),prior) || prior == id) return err.fail("The import record is unreadable. The folders were preserved.");
    const auto name = record.substr(after,record.size()-after-1);
    if (!component(name) || name.size() > 91 || kind(data + "/modsets") != Kind::dir)
        return err.fail("The recorded mod destination is invalid. The folders were preserved.");
    const auto dest = data + "/modsets/" + name, old = work + "/old", fresh = work + "/new";
    const auto dk = kind(dest), okind = kind(old), nk = kind(fresh);
    if ((dk != Kind::dir && dk != Kind::missing) || (okind != Kind::dir && okind != Kind::missing) ||
        (nk != Kind::dir && nk != Kind::missing)) return err.fail("An import folder changed type. Its contents were preserved.");
    if (dk == Kind::dir && receipt(dest) == id && nk == Kind::missing) {
        // Publication completed. The old receipt was verified before either rename.
        if (okind == Kind::dir && (!prior || receipt(old) != prior ||
            !move_new(old, work + "/discard"))) return err.fail("The previous mod changed during import. It was preserved.");
        if ((!prior && kind(work + "/discard") != Kind::missing) || !remove_owned(work + "/discard")) return err.fail("Could not finish cleaning up the previous mod.");
    } else {
        if (okind == Kind::dir) {
            if (dk != Kind::missing || !prior || receipt(old) != prior || !move_new(old, dest))
                return err.fail("Could not safely restore the previous mod. Its backup was preserved.");
        } else if (prior && (dk != Kind::dir || receipt(dest) != prior)) {
            return err.fail("The previous mod is missing or changed. The import work folder was preserved.");
        }
        if (!remove_owned(fresh)) return err.fail("Could not remove the incomplete staged mod.");
    }
    return (!unlink(journal.c_str()) && !rmdir(work.c_str())) || err.fail("Could not finish the mod import cleanup.");
}
bool alias_free(const std::string &parent, const std::string &name) {
    DIR *d = opendir(parent.c_str());
    if (!d) return false;
    bool ok = true;
    const auto key = fold(name);
    for (;;) {
        errno = 0;
        const dirent *item = readdir(d);
        if (!item) { ok = !errno; break; }
        if (key == fold(item->d_name) && name != item->d_name) { ok = false; break; }
    }
    return !closedir(d) && ok;
}
void hash(uint64_t &fingerprint, const std::string &s) {
    for (unsigned char c : s) fingerprint = (fingerprint ^ c) * UINT64_C(1099511628211);
    fingerprint = (fingerprint ^ 0xff) * UINT64_C(1099511628211);
}
bool catalog(unzFile z, std::vector<Entry> &entries, IzModArchive &info, Error err) {
    unz_global_info64 global{};
    if (!z || unzGetGlobalInfo64(z, &global) != UNZ_OK || !global.number_entry ||
        global.number_entry > MaxCount || unzGoToFirstFile(z) != UNZ_OK)
        return err.fail("Unreadable ZIP or entry count outside 1-4096.");
    size_t names = 0;
    for (unsigned i = 0; i < global.number_entry; ++i) {
        char bytes[362];
        unz_file_info64 meta{};
        if (unzGetCurrentFileInfo64(z, &meta, bytes, sizeof bytes, nullptr, 0, nullptr, 0) != UNZ_OK ||
            !meta.size_filename || meta.size_filename >= sizeof bytes || (names += meta.size_filename) > 256*1024)
            return err.fail("A ZIP filename is invalid or the catalog is too large.");
        std::string name(bytes,meta.size_filename);
        const bool dir = name.back() == '/';
        if (dir) name.pop_back();
        const unsigned mode = (meta.external_fa >> 16) & 0170000;
        if ((mode && mode != (dir ? 0040000u : 0100000u)) || (meta.external_fa & 0x08) ||
            ((meta.external_fa & 0x10) && !dir) || (meta.flag & ~(0x800u | 8u | 6u)) ||
            (meta.compression_method != 0 && meta.compression_method != Z_DEFLATED))
            return err.fail("Only regular, unencrypted, stored or Deflate ZIP resources are supported.");
        if (!safe_path(name)) return err.fail("The archive contains an unsafe path or unsupported code or patch file.");
        if (meta.uncompressed_size > 128*MiB || info.bytes + meta.uncompressed_size > MaxSize || (dir && meta.uncompressed_size))
            return err.fail("The archive exceeds 128 MiB per file or 512 MiB extracted.");
        info.bytes += meta.uncompressed_size;
        entries.push_back({name,dir,meta.uncompressed_size,meta.crc});
        if (i+1 < global.number_entry && unzGoToNextFile(z) != UNZ_OK) return err.fail("The ZIP catalog is incomplete.");
    }
    // Accept either romfs/ at the archive root or one ordinary enclosing folder.
    const std::string first = entries.front().path.substr(0,entries.front().path.find('/'));
    const bool wrapped = first != "romfs" && first != "about.txt";
    struct Node { std::string spelling; bool dir, explicit_entry; };
    std::map<std::string,Node> paths;
    bool resources = false;
    info.catalog = UINT64_C(14695981039346656037);
    for (auto &item : entries) {
        if (wrapped) {
            if (item.path == first && item.dir) { item.path.clear(); continue; }
            if (item.path.compare(0,first.size()+1,first + "/"))
                return err.fail("Use romfs/ at the root or one enclosing folder.");
            item.path.erase(0,first.size()+1);
        }
        const auto &p = item.path;
        if (!(p == "romfs" && item.dir) && p.compare(0,6,"romfs/") &&
            !(p == "about.txt" && !item.dir && item.size <= 16*1024))
            return err.fail("A resource pack must contain romfs/ and may include a small about.txt.");
        if (!item.dir) { ++info.files; if (!p.compare(0,6,"romfs/")) resources = true; }
        hash(info.catalog,p); hash(info.catalog,hex(item.size)); hash(info.catalog,hex(item.crc)); hash(info.catalog,item.dir?"D":"F");
        for (size_t pos = 0;;) {
            pos = p.find('/',pos);
            const bool last = pos == std::string::npos;
            const auto part = p.substr(0,pos);
            const bool dir = !last || item.dir;
            auto at = paths.emplace(fold(part),Node{part,dir,last});
            if (!at.second) {
                auto &e = at.first->second;
                if (e.spelling != part || e.dir != dir || (last && e.explicit_entry))
                    return err.fail("Two ZIP entries collide by case, type or filename.");
                if (last) e.explicit_entry = true;
            }
            if (last) break;
            ++pos;
        }
    }
    return resources || err.fail("The ZIP has no RomFS resource files.");
}
bool code_signature(const unsigned char *p, size_t n) {
    for (const char *marker : {"NSO0","KIP1","NSP0","PATCH","IPS32","BPS1","\x7f""ELF","\0asm"}) {
        const size_t len = marker[0] ? std::strlen(marker) : 4;
        if (n >= len && !std::memcmp(p,marker,len)) return true;
    }
    return (n >= 2 && p[0] == 'M' && p[1] == 'Z') || (n >= 20 && !std::memcmp(p + 16,"NRO0",4));
}
bool extract(unzFile z,const std::vector<Entry> &list,const std::string &stage,void (*progress)(void*,const char*),void *ctx,Error err) {
    if (unzGoToFirstFile(z) != UNZ_OK) return err.fail("Could not rewind the ZIP.");
    std::vector<unsigned char> bytes(64*1024);
    std::set<std::string> directories;
    for (size_t i = 0; i < list.size(); ++i) {
        const auto &item = list[i];
        if (i && unzGoToNextFile(z) != UNZ_OK) return err.fail("The ZIP changed during extraction.");
        if (item.path.empty()) continue;
        size_t pos = 0;
        for (;;) {
            pos = item.path.find('/',pos);
            if (pos == std::string::npos && !item.dir) break;
            const auto sub = item.path.substr(0,pos);
            if (directories.insert(sub).second && mkdir((stage + "/" + sub).c_str(),0777))
                return err.fail("Two directory names collide on this card, or the card is full.");
            if (pos == std::string::npos) break;
            ++pos;
        }
        if (item.dir) continue;
        const auto path = stage + "/" + item.path;
        const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd < 0) return err.fail("A resource name collides on this card, or a staged file could not be created.");
        bool ok = unzOpenCurrentFile(z) == UNZ_OK;
        const bool opened = ok;
        uint64_t count = 0;
        uLong checksum = crc32(0, Z_NULL, 0);
        unsigned char header[20]; size_t used = 0;
        while (ok) {
            const int n = unzReadCurrentFile(z,bytes.data(),bytes.size());
            if (!n) break;
            if (n < 0 || count + static_cast<unsigned>(n) > item.size) { ok = false; break; }
            const auto take = std::min(sizeof header-used,static_cast<size_t>(n));
            if (take) { std::memcpy(header+used,bytes.data(),take); used+=take; }
            if (code_signature(header,used) || !write_all(fd,bytes.data(),n)) { ok = false; break; }
            count += n; checksum = crc32(checksum,bytes.data(),n);
        }
        if (opened && unzCloseCurrentFile(z) != UNZ_OK) ok = false;
        ok = ok && count == item.size && checksum == item.crc && !fsync(fd);
        if (close(fd) || !ok) return err.fail("A file failed the resource, size, CRC or card-write check.");
        FILE *verify = std::fopen(path.c_str(), "rb");
        if (!verify) return err.fail("Could not read back a staged resource.");
        checksum = crc32(0, Z_NULL, 0); count = 0;
        for (size_t n; (n = std::fread(bytes.data(), 1, bytes.size(), verify));) {
            count += n; checksum = crc32(checksum, bytes.data(), n);
        }
        ok = !std::ferror(verify) && count == item.size && checksum == item.crc;
        if (std::fclose(verify) || !ok) return err.fail("The staged resource failed read-back verification.");
        if (progress) progress(ctx,item.path.c_str());
        checkpoint("file");
    }
    return true;
}
bool inspect(const std::string &data, const std::string &archive, unzFile z, std::vector<Entry> &entries, IzModArchive &info, Error err) {
    const auto name = archive.substr(0,archive.size()-4), parent = data + "/modsets", destination = parent + "/" + name;
    if (kind(data) != Kind::dir || !ensure(parent) || !alias_free(parent,name) || destination.size() >= 0x300)
        return err.fail("The mod directory is unavailable or the pack name collides on this card.");
    const auto k = kind(destination);
    if (k != Kind::missing && (k != Kind::dir || !(info.previous = receipt(destination))))
        return err.fail("A manually installed pack already uses this name. Rename the ZIP to import separately.");
    std::snprintf(info.name,sizeof info.name,"%s",name.c_str());
    if (!catalog(z,entries,info,err)) return false;
    struct statvfs space{};
    if (statvfs(data.c_str(),&space) || !space.f_frsize) return err.fail("Could not check free space on the card.");
    const uint64_t unit = std::max<uint64_t>(space.f_frsize, space.f_bsize);
    uint64_t clusters = 4;
    std::set<std::string> dirs;
    for (const auto &item : entries) {
        if (data.size() + sizeof(Work) + 5 + item.path.size() >= 0x300) return err.fail("A resource path exceeds the card path limit.");
        for (size_t pos = item.path.find('/'); pos != std::string::npos; pos = item.path.find('/',pos+1))
            dirs.insert(item.path.substr(0,pos));
        if (item.dir) dirs.insert(item.path);
        else clusters += (item.size + unit - 1) / unit;
    }
    const uint64_t free_clusters = space.f_bavail / (unit / space.f_frsize);
    return free_clusters >= clusters + dirs.size() || err.fail("There is insufficient free space to stage and verify this pack.");
}
bool source_path(const std::string &data,const char *archive,std::string &path,Error err) {
    if (!archive || !zip_name(archive) || kind(data) != Kind::dir || kind(data + "/modsets.inbox") != Kind::dir)
        return err.fail("Invalid ZIP inbox or archive name.");
    path = data + "/modsets.inbox/" + archive;
    struct stat st{};
    return (!lstat(path.c_str(),&st) && S_ISREG(st.st_mode) && st.st_size > 0 && uint64_t(st.st_size) <= MaxSize) ||
        err.fail("Choose a regular ZIP file up to 512 MiB.");
}
} // namespace

bool iz_modarchives_list(const char *data,char *error,size_t room) {
    const Error err{error,room}; inbox.clear();
    if (!data || !*data || !ensure(data)) return err.fail("Could not open the game data folder.");
    const auto parent = std::string(data) + "/modsets.inbox";
    if (!recover(data,err)) return false;
    if (!ensure(parent)) return err.fail("Could not open the mod ZIP inbox.");
    DIR *d = opendir(parent.c_str());
    if (!d) return err.fail("Could not read the mod ZIP inbox.");
    bool ok = true;
    for (;;) {
        errno = 0;
        const dirent *entry = readdir(d);
        if (!entry) { ok = !errno; break; }
        const std::string name(entry->d_name);
        if (zip_name(name) && kind(parent + "/" + name) == Kind::file) inbox.push_back(name);
        if (inbox.size() > 128) { ok = false; break; }
    }
    std::sort(inbox.begin(),inbox.end());
    return (!closedir(d) && ok) || err.fail("The inbox is unreadable or has more than 128 ZIP files.");
}
int iz_modarchives_count() { return static_cast<int>(inbox.size()); }
const char *iz_modarchive_name(int row) { return inbox[row].c_str(); }
bool iz_modarchive_recover(const char *data,char *error,size_t room) {
    return data && *data && recover(data,{error,room});
}
bool iz_modarchive_inspect(const char *data,const char *archive,IzModArchive *info,char *message,size_t room) {
    Error err{message,room}; std::string path;
    if (message && room) message[0] = 0;
    if (!data || !info || !source_path(data,archive,path,err) || !recover(data,err)) return false;
    *info = {}; Zip z(path); std::vector<Entry> files;
    return inspect(data,archive,z.handle,files,*info,err);
}
bool iz_modarchive_install(const char *data,const char *archive,const IzModArchive *reviewed,
                           void (*progress)(void*,const char*),void *ctx,char *message,size_t room) {
    Error err{message,room}; std::string path;
    if (message && room) message[0] = 0;
    if (!data || !reviewed || !source_path(data,archive,path,err) || !recover(data,err)) return false;
    Zip z(path); std::vector<Entry> files; IzModArchive info{};
    if (!inspect(data,archive,z.handle,files,info,err)) return false;
    if (std::strcmp(info.name,reviewed->name) || info.previous != reviewed->previous || info.catalog != reviewed->catalog ||
        info.bytes != reviewed->bytes || info.files != reviewed->files) return err.fail("The ZIP or installed pack changed. Review it again.");
    const auto work = std::string(data) + Work, fresh = work + "/new", old = work + "/old";
    const auto dest = std::string(data) + "/modsets/" + info.name;
    if (mkdir(work.c_str(),0777)) return err.fail("Another import is already active.");
    uint64_t id = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) ^ info.catalog;
    if (!id || id == info.previous) id = info.previous == 1 ? 2 : 1;
    const auto record = std::string("BreRun RomFS import 1\n") + hex(id) + " " + hex(info.previous) + "\n" + info.name + "\n";
    const auto temp = work + "/transaction.tmp", journal = work + "/transaction";
    bool ok = create_text(temp,record) && move_new(temp,journal) && !mkdir(fresh.c_str(),0777);
    checkpoint("stage");
    if (ok) ok = extract(z.handle,files,fresh,progress,ctx,err) && create_text(fresh + Receipt,hex(id));
    if (ok && info.previous) ok = receipt(dest) == info.previous && move_new(dest,old);
    checkpoint("before-publish");
    if (ok) ok = move_new(fresh,dest);
    checkpoint("published");
    if (!recover(data,err)) return false;
    if (!ok) {
        if (message && room && *message) return false;
        return err.fail("The import could not be committed. The previous pack was preserved.");
    }
    return true;
}
