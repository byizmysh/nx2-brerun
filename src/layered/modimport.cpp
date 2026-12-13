// SPDX-License-Identifier: GPL-2.0-or-later
#include "modimport.h"
#include "../game_layout.h"
#include "resource_io.hpp"
#include <minizip/unzip.h>
#include <archive.h>
#include <archive_entry.h>
#include "../mod_archive.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <locale.h>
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
using namespace brerun_resources;
constexpr size_t MaxCount = 4096;
constexpr char Receipt[] = "/.brerun-resource-id";
constexpr char Work[] = IZ_MODIMPORT_WORK;
std::vector<std::string> inbox;
std::vector<std::string> inbox_status;
constexpr char SourceReceipt[] = "/.brerun-source-zip";
std::string source_record(const char *archive, const IzModArchive &info) {
    return std::string(iz_mod_archive_suffix(archive) == 3 ? "BreRun installed 7z 1\n" : "BreRun installed ZIP 1\n") + hex(info.program) + " " + hex(info.catalog) + "\n" + archive + "\n";
}
struct Entry {
    std::string path;
    bool dir;
    uint64_t size;
    unsigned long crc;
    bool crc_known;
    std::string original;
};
#include "modarchive.hpp"
struct Error {
    char *text; size_t room;
    bool fail(const char *message) const { if (text && room) std::snprintf(text, room, "%s", message); return false; }
};
bool archive_name(const std::string &n) {
    const auto suffix = iz_mod_archive_suffix(n.c_str());
    return suffix && n.size() < sizeof(IzModArchive::name) && n.size()-suffix <= 91 && component(n) &&
        component(n.substr(0, n.size()-suffix));
}
uint64_t receipt(const std::string &dir) {
    const auto s = read_text(dir + Receipt);
    uint64_t id;
    return parse_id(s, id) ? id : 0;
}
void checkpoint(const char *step);
#ifdef IZ_MODIMPORT_TEST
extern "C" void iz_modimport_checkpoint(const char *);
void checkpoint(const char *step) { iz_modimport_checkpoint(step); }
#else
void checkpoint(const char *) {}
#endif
bool recover_delete(const std::string &data, Error err);
bool recover(const std::string &data, Error err) {
    if (!iz_game_layout_ready(data.c_str())) return err.fail("Finish the game data migration before opening Mods.");
    if (!recover_delete(data, err)) return false;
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
    if (!component(name) || name.size() > 91 || kind(data + "/mods") != Kind::dir)
        return err.fail("The recorded mod destination is invalid. The folders were preserved.");
    const auto dest = data + "/mods/" + name, old = work + "/old", fresh = work + "/new";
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
// Container directories are not resources. Validate their spelling before
// recognizing and removing a standard Atmosphere/TitleID wrapper.
bool container_path(const std::string &path) {
    if (path.empty() || path.size() > 360) return false;
    size_t at = 0; unsigned depth = 0;
    for (;;) {
        const auto end = path.find('/', at);
        if (!component(path.substr(at, end-at)) || ++depth > 20) return false;
        if (end == std::string::npos) return true;
        at = end + 1;
    }
}
bool resource_root(const std::string &root, uint64_t program) {
    std::vector<std::string> parts;
    for (size_t at = 0;;) {
        const auto end = root.find('/', at);
        parts.push_back(root.substr(at, end-at));
        if (end == std::string::npos) break;
        at = end+1;
    }
    if (fold(parts.back()) != "romfs") return false;
    parts.pop_back();
    if (parts.empty()) return true;
    auto scoped = [&](size_t start) {
        const auto count = parts.size()-start;
        size_t id_at = start;
        if (count == 3 && fold(parts[start]) == "atmosphere" &&
            (fold(parts[start+1]) == "contents" || fold(parts[start+1]) == "titles")) id_at += 2;
        else if (count == 2 && (fold(parts[start]) == "contents" || fold(parts[start]) == "titles")) ++id_at;
        else if (count != 1) return false;
        uint64_t id;
        return program && parse_id(fold(parts[id_at]), id) && id == program;
    };
    if (scoped(0)) return true;
    uint64_t id;
    // A sixteen-digit wrapper is an identity, never an arbitrary pack name.
    if (parts.size() == 1) return !parse_id(fold(parts[0]), id) && safe_path(parts[0]);
    return safe_path(parts[0]) && scoped(1);
}
bool documentation(const Entry &item, const std::string &root) {
    const auto slash = item.path.rfind('/');
    const auto parent = slash == std::string::npos ? std::string() : item.path.substr(0,slash+1);
    const auto name = fold(item.path.substr(slash == std::string::npos ? 0 : slash+1));
    static const std::set<std::string> docs = {"readme", "readme.txt", "readme.md", "license", "license.txt", "license.md", "credits.txt"};
    return !item.dir && item.size <= 64*1024 && !root.compare(0,parent.size(),parent) && docs.count(name);
}
bool catalog(ModArchive &z, std::vector<Entry> &entries, IzModArchive &info, Error err) {
    if (z.seven && !z.content_fingerprint(z.fingerprint)) return err.fail("Could not read the 7z archive, or installation was cancelled.");
    if (!z.reset()) return err.fail("Could not open this ZIP or 7z archive. Use an unencrypted, complete archive.");
    unz_global_info64 global{};
    if (!z.seven && (unzGetGlobalInfo64(z.zip, &global) != UNZ_OK || !global.number_entry || global.number_entry > MaxCount))
        return err.fail("Unreadable ZIP or entry count outside 1-4096.");
    size_t names = 0;
    for (;;) {
        Entry entry{};
        const int status = z.next(entry);
        if (!status) break;
        if (status < 0) return err.fail("Unreadable archive, unsupported compression, encrypted data, or non-regular entries.");
        if (entries.size() >= MaxCount || (names += entry.original.size()) > 256*1024)
            return err.fail("The archive catalog exceeds 4096 entries or 256 KiB of names.");
        if (!container_path(entry.path)) return err.fail("The archive contains an unsafe path.");
        if (entry.size > INT64_MAX || (entry.dir && entry.size))
            return err.fail("The archive contains invalid or unsupported resource sizes.");
        entries.push_back(std::move(entry));
    }
    if (entries.empty() || (!z.seven && entries.size() != global.number_entry)) return err.fail("The archive catalog is empty or incomplete.");
    std::string root;
    for (const auto &item : entries) {
        if (item.dir) continue;
        // The first RomFS component separates the package from game resources.
        const auto lower = fold(item.path);
        const size_t at = !lower.compare(0,6,"romfs/") ? 0 : lower.find("/romfs/");
        if (at == std::string::npos) continue;
        const auto found = item.path.substr(0,at ? at+6 : 5);
        if (!resource_root(found,info.program)) return err.fail("The archive layout or TitleID does not match this game.");
        if (!root.empty() && root != found) return err.fail("The archive contains multiple RomFS roots. Choose one pack for this game.");
        root = found;
    }
    if (root.empty()) return err.fail("The archive has no RomFS resource files.");
    const auto base = root.substr(0,root.size()-5);
    struct Node { std::string spelling; bool dir, explicit_entry; };
    std::map<std::string,Node> paths;
    bool resources = false;
    info.catalog = UINT64_C(14695981039346656037);
    hash(info.catalog,hex(info.program));
    // libarchive checks per-file 7z CRCs while reading, but does not expose them.
    // Bind reviews and automatic-install receipts to the entire compressed file.
    if (z.seven) hash(info.catalog,hex(z.fingerprint));
    for (auto &item : entries) {
        // Bind the review to the complete original catalog, including docs.
        const auto &p = item.path;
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
                    return err.fail("Two archive entries collide by case, type or filename.");
                if (last) e.explicit_entry = true;
            }
            if (last) break;
            ++pos;
        }
        if (item.dir && !root.compare(0,p.size()+1,p + "/")) { item.path.clear(); continue; }
        if (documentation(item,root)) { item.path.clear(); continue; }
        const bool about = fold(p) == fold(base) + "about.txt" && !item.dir && item.size <= 16*1024;
        if ((p != root || !item.dir) && p.compare(0,root.size()+1,root + "/") && !about)
            return err.fail("The archive contains files outside this RomFS pack. Code, patches and multiple game packs are not supported.");
        item.path.erase(0,base.size());
        if (about) item.path = "about.txt";
        else item.path.replace(0,5,"romfs");
        if (!safe_path(item.path)) return err.fail("The archive contains unsupported code or patch files.");
        if (item.size > UINT64_MAX-info.bytes) return err.fail("The resource sizes overflow the archive catalog.");
        info.bytes += item.size;
        if (!item.dir) { ++info.files; if (!item.path.compare(0,6,"romfs/")) resources = true; }
    }
    return resources || err.fail("The archive has no RomFS resource files.");
}
bool extract(ModArchive &z,const std::vector<Entry> &list,const std::string &stage,void (*progress)(void*,const char*),void *ctx,Error err,
             bool (*stop)(void*) = nullptr) {
    if (!z.reset()) return err.fail("Could not reopen the archive.");
    std::vector<unsigned char> bytes(64*1024);
    std::set<std::string> directories;
    for (size_t i = 0; i < list.size(); ++i) {
        if (stop && stop(ctx)) return err.fail("Archive saved. Installation will resume when you open Mods.");
        const auto &item = list[i];
        Entry current{};
        if (z.next(current) != 1 || current.original != item.original || current.dir != item.dir ||
            current.size != item.size || current.crc != item.crc) return err.fail("The archive changed during extraction.");
        if (item.path.empty()) {
            if (item.dir) continue;
            // Author documentation stays in the original archive. Check it too,
            // without installing arbitrary files beside game data.
            if (!z.begin_file()) return err.fail("Could not read the archive documentation.");
            uint64_t count = 0; bool ok = true;
            for (;;) {
                const int n = z.read_file(bytes.data(),bytes.size());
                if (n <= 0) { ok = n == 0; break; }
                count += static_cast<unsigned>(n);
                if (count > item.size) { ok = false; break; }
            }
            if (!z.finish_file() || !ok || count != item.size)
                return err.fail("The archive documentation failed its size or CRC check.");
            continue;
        }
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
        bool ok = z.begin_file();
        const bool opened = ok;
        uint64_t count = 0;
        uLong checksum = crc32(0, Z_NULL, 0);
        unsigned char header[20]; size_t used = 0;
        while (ok) {
            if (stop && stop(ctx)) { ok = false; break; }
            const int n = z.read_file(bytes.data(),bytes.size());
            if (!n) break;
            if (n < 0 || count + static_cast<unsigned>(n) > item.size) { ok = false; break; }
            const auto take = std::min(sizeof header-used,static_cast<size_t>(n));
            if (take) { std::memcpy(header+used,bytes.data(),take); used+=take; }
            if (code_signature(header,used) || !write_all(fd,bytes.data(),n)) { ok = false; break; }
            count += n; checksum = crc32(checksum,bytes.data(),n);
        }
        if (opened && !z.finish_file()) ok = false;
        const uLong expected_crc = item.crc_known ? item.crc : checksum;
        ok = ok && count == item.size && checksum == expected_crc && !fsync(fd);
        if (close(fd) || !ok) return err.fail("A file failed the resource, size, CRC or card-write check.");
        FILE *verify = std::fopen(path.c_str(), "rb");
        if (!verify) return err.fail("Could not read back a staged resource.");
        checksum = crc32(0, Z_NULL, 0); count = 0;
        for (size_t n; (n = std::fread(bytes.data(), 1, bytes.size(), verify));) {
            if (stop && stop(ctx)) { ok = false; break; }
            count += n; checksum = crc32(checksum, bytes.data(), n);
        }
        ok = ok && !std::ferror(verify) && count == item.size && checksum == expected_crc;
        if (std::fclose(verify) || !ok) return err.fail("The staged resource failed read-back verification.");
        if (progress) progress(ctx,item.path.c_str());
        checkpoint("file");
    }
    Entry extra{}; uint64_t current = 0;
    return (z.next(extra) == 0 && (!z.seven || (z.content_fingerprint(current) && current == z.fingerprint))) ||
        err.fail("The archive changed or failed its final integrity check.");
}
bool inspect(const std::string &data, const std::string &archive, ModArchive &z, std::vector<Entry> &entries, IzModArchive &info, Error err, bool ready = false) {
    const auto name = archive.substr(0,archive.size()-iz_mod_archive_suffix(archive.c_str())), parent = data + "/mods", destination = parent + "/" + name;
    if (kind(data) != Kind::dir || !ensure(parent) || !alias_free(parent,name) || destination.size() >= 0x300)
        return err.fail("The mod directory is unavailable or the pack name collides on this card.");
    const auto k = kind(destination);
    if (k != Kind::missing && (k != Kind::dir || !(info.previous = receipt(destination))))
        return err.fail("A manually installed pack already uses this name. Rename the archive to import separately.");
    std::snprintf(info.name,sizeof info.name,"%s",name.c_str());
    if (!ready && !catalog(z,entries,info,err)) return false;
    struct statvfs space{};
    if (statvfs(data.c_str(),&space) || !space.f_frsize) return err.fail("Could not check free space on the card.");
    const uint64_t unit = std::max<uint64_t>(space.f_frsize, space.f_bsize);
    uint64_t available = space.f_bavail / (unit / space.f_frsize);
    if (available < 4) return err.fail("There is insufficient free space to stage and verify this pack.");
    available -= 4;
    std::set<std::string> dirs;
    for (const auto &item : entries) {
        if (item.path.empty()) continue;
        if (data.size() + sizeof(Work) + 5 + item.path.size() >= 0x300) return err.fail("A resource path exceeds the card path limit.");
        for (size_t pos = item.path.find('/'); pos != std::string::npos; pos = item.path.find('/',pos+1))
            dirs.insert(item.path.substr(0,pos));
        if (item.dir) dirs.insert(item.path);
        else {
            const uint64_t clusters = item.size / unit + (item.size % unit != 0);
            if (clusters > available) return err.fail("There is insufficient free space to stage and verify this pack.");
            available -= clusters;
        }
    }
    return available >= dirs.size() || err.fail("There is insufficient free space to stage and verify this pack.");
}
bool source_path(const std::string &data,const char *archive,std::string &path,Error err) {
    if (!archive || !archive_name(archive) || kind(data) != Kind::dir || kind(data + "/downloads") != Kind::dir)
        return err.fail("Invalid mod archive inbox or archive name.");
    path = data + "/downloads/" + archive;
    struct stat st{};
    return (!lstat(path.c_str(),&st) && S_ISREG(st.st_mode) && st.st_size > 0) ||
        err.fail("Choose a non-empty regular ZIP or 7z file.");
}
bool installed_record(const std::string &data, const std::string &record, std::string &path, Error err) {
    const auto root = data + "/downloads/.brerun-installed";
    const std::string owner = "BreRun installed ZIP records 1\n";
    if (!ensure(root) || (read_text(root + "/owner") != owner &&
        resume_owner_marker(root, owner) != OwnerMarker::complete))
        return err.fail("Could not open the installed archive records. Existing files were preserved.");
    uint64_t key = UINT64_C(14695981039346656037);
    hash(key, record);
    path = root + "/" + hex(key);
    const auto type = kind(path);
    if (type != Kind::missing && type != Kind::dir)
        return err.fail("An installed archive record changed type. Existing files were preserved.");
    return true;
}
bool remember_installed(const std::string &path, const std::string &record, Error err) {
    if (read_text(path + "/owner") == record) return true;
    return (ensure(path) && resume_owner_marker(path,record) == OwnerMarker::complete) ||
        err.fail("Pack installed, but its archive record could not be saved. Reopen Mods to finish.");
}
// Builds before automatic installation have only the ownership receipt. Adopt
// those packs by checking every resource and the entire tree, without rewriting
// the pack, its selection, or any profile. Edited and manual packs stay untouched.
bool legacy_pack_matches(const std::string &root, const std::vector<Entry> &entries,
                         bool (*stop)(void*), void *ctx) {
    std::map<std::string,const Entry *> files;
    std::set<std::string> directories;
    for (const auto &item : entries) {
        if (!item.crc_known) return false; // Older builds never imported 7z packs.
        if (item.path.empty()) continue;
        if (item.dir) directories.insert(item.path);
        else files.emplace(item.path,&item);
        for (size_t at = item.path.find('/'); at != std::string::npos; at = item.path.find('/',at+1))
            directories.insert(item.path.substr(0,at));
    }
    size_t seen_files = 0, seen_dirs = 0;
    std::vector<unsigned char> buffer(64*1024);
    auto walk = [&](auto &&self, const std::string &relative) -> bool {
        const auto path = root + (relative.empty() ? "" : "/" + relative);
        if (stop && stop(ctx)) return false;
        if (relative == Receipt+1) return kind(path) == Kind::file && receipt(root);
        const auto entry = files.find(relative);
        if (entry != files.end()) {
            struct stat st{};
            if (lstat(path.c_str(),&st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
                static_cast<uint64_t>(st.st_size) != entry->second->size) return false;
            FILE *file = std::fopen(path.c_str(),"rb");
            if (!file) return false;
            uint64_t size = 0; uLong crc = crc32(0,Z_NULL,0); bool ok = true;
            for (size_t n; (n = std::fread(buffer.data(),1,buffer.size(),file));) {
                if ((stop && stop(ctx)) || n > entry->second->size-size) { ok = false; break; }
                size += n; crc = crc32(crc,buffer.data(),n);
            }
            ok = ok && !std::ferror(file) && size == entry->second->size && crc == entry->second->crc;
            if (std::fclose(file) || !ok) return false;
            ++seen_files; return true;
        }
        if ((!relative.empty() && !directories.count(relative)) || kind(path) != Kind::dir) return false;
        DIR *dir = opendir(path.c_str());
        if (!dir) return false;
        bool ok = true;
        for (;;) {
            errno = 0; const dirent *entry = readdir(dir);
            if (!entry) { ok = !errno; break; }
            const std::string name(entry->d_name);
            if (name == "." || name == "..") continue;
            if (!self(self,relative.empty() ? name : relative + "/" + name)) { ok = false; break; }
        }
        if (closedir(dir) || !ok) return false;
        if (!relative.empty()) ++seen_dirs;
        return true;
    };
    return walk(walk,"") && seen_files == files.size() && seen_dirs == directories.size();
}
} // namespace

bool iz_modarchives_list(const char *data,char *error,size_t room) {
    const Error err{error,room}; inbox.clear(); inbox_status.clear();
    if (!data || !*data || !ensure(data)) return err.fail("Could not open the game data folder.");
    const auto parent = std::string(data) + "/downloads";
    if (!recover(data,err)) return false;
    if (!ensure(parent)) return err.fail("Could not open the mod archive inbox.");
    DIR *d = opendir(parent.c_str());
    if (!d) return err.fail("Could not read the mod archive inbox.");
    bool ok = true;
    for (;;) {
        errno = 0;
        const dirent *entry = readdir(d);
        if (!entry) { ok = !errno; break; }
        const std::string name(entry->d_name);
        if (archive_name(name) && kind(parent + "/" + name) == Kind::file) inbox.push_back(name);
        if (inbox.size() > 128) { ok = false; break; }
    }
    std::sort(inbox.begin(),inbox.end());
    inbox_status.resize(inbox.size(), "Saved archive");
    return (!closedir(d) && ok) || err.fail("The inbox is unreadable or has more than 128 archives.");
}
int iz_modarchives_count() { return static_cast<int>(inbox.size()); }
const char *iz_modarchive_name(int row) { return inbox[row].c_str(); }
const char *iz_modarchive_status(int row) { return inbox_status[row].c_str(); }
bool iz_modarchive_recover(const char *data,char *error,size_t room) {
    return data && *data && recover(data,{error,room});
}
bool iz_modarchive_inspect(const char *data,const char *archive,uint64_t program,IzModArchive *info,char *message,size_t room) {
    Error err{message,room}; std::string path;
    if (message && room) message[0] = 0;
    if (!data || !info || !source_path(data,archive,path,err) || !recover(data,err)) return false;
    *info = {}; info->program = program; ModArchive z(path); std::vector<Entry> files;
    return inspect(data,archive,z,files,*info,err);
}
static bool commit_archive(const char *data,const char *archive,ModArchive &z,const std::vector<Entry> &files,
                           const IzModArchive &info,void (*progress)(void*,const char*),void *ctx,
                           char *message,size_t room,bool (*stop)(void*)) {
    const Error err{message,room};
    const auto source = source_record(archive, info);
    std::string remembered;
    if (!installed_record(data,source,remembered,err)) return false;
    if (stop && stop(ctx)) return err.fail("Archive saved. Installation will resume when you open Mods.");
    const auto work = std::string(data) + Work, fresh = work + "/new", old = work + "/old";
    const auto dest = std::string(data) + "/mods/" + info.name;
    if (mkdir(work.c_str(),0777)) return err.fail("Another import is already active.");
    uint64_t id = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) ^ info.catalog;
    if (!id || id == info.previous) id = info.previous == 1 ? 2 : 1;
    const auto record = std::string("BreRun RomFS import 1\n") + hex(id) + " " + hex(info.previous) + "\n" + info.name + "\n";
    const auto temp = work + "/transaction.tmp", journal = work + "/transaction";
    bool ok = create_text(temp,record) && move_new(temp,journal) && !mkdir(fresh.c_str(),0777);
    checkpoint("stage");
    if (ok) ok = extract(z,files,fresh,progress,ctx,err,stop) && create_text(fresh + Receipt,hex(id)) &&
                 create_text(fresh + SourceReceipt, source);
    if (ok && stop && stop(ctx)) ok = false;
    if (ok && info.previous) ok = receipt(dest) == info.previous && move_new(dest,old);
    checkpoint("before-publish");
    if (ok) ok = move_new(fresh,dest);
    checkpoint("published");
    if (!recover(data,err)) return false;
    if (!ok) {
        if (message && room && *message) return false;
        return err.fail("The import could not be committed. The previous pack was preserved.");
    }
    checkpoint("before-remember");
    if (!remember_installed(remembered,source,err)) return false;
    checkpoint("remembered");
    return true;
}

static bool install_archive(const char *data,const char *archive,uint64_t program,const IzModArchive *reviewed,
                           void (*progress)(void*,const char*),void *ctx,char *message,size_t room, bool (*stop)(void*)) {
    Error err{message,room}; std::string path;
    if (message && room) message[0] = 0;
    if (!data || !reviewed || !source_path(data,archive,path,err) || !recover(data,err)) return false;
    if (program != reviewed->program) return err.fail("The selected game changed. Review this archive again.");
    ModArchive z(path,stop,ctx); std::vector<Entry> files; IzModArchive info{};
    info.program = program;
    if (!inspect(data,archive,z,files,info,err)) return false;
    if (std::strcmp(info.name,reviewed->name) || info.previous != reviewed->previous || info.catalog != reviewed->catalog ||
        info.bytes != reviewed->bytes || info.files != reviewed->files) return err.fail("The archive or installed pack changed. Review it again.");
    return commit_archive(data,archive,z,files,info,progress,ctx,message,room,stop);
}

bool iz_modarchive_install(const char *data,const char *archive,uint64_t program,const IzModArchive *reviewed,
                           void (*progress)(void*,const char*),void *ctx,char *message,size_t room) {
    return install_archive(data,archive,program,reviewed,progress,ctx,message,room,nullptr);
}

int iz_modarchive_auto(const char *data,const char *archive,uint64_t program,bool uploaded,bool (*stop)(void*),
                       void (*progress)(void*,const char*),void *ctx,char *message,size_t room) {
    const Error err{message,room};
    if (message && room) message[0] = 0;
    std::string path;
    if (!data || !source_path(data,archive,path,err) || !recover(data,err)) return -1;
    // Check the catalog before consulting receipts, but do not demand room for
    // another extracted copy of an already installed (or deliberately deleted) pack.
    IzModArchive info{}; info.program = program;
    ModArchive zip(path,stop,ctx); std::vector<Entry> entries;
    if (!catalog(zip,entries,info,err)) return -1;
    const auto record = source_record(archive,info);
    std::string remembered;
    if (!installed_record(data,record,remembered,err)) return -1;
    const auto destination = std::string(data) + "/mods/" + std::string(archive).substr(0,std::strlen(archive)-iz_mod_archive_suffix(archive));
    // History suppresses offline reimports (including deliberate deletions).
    // An explicit upload must match the current pack, not a past installation.
    if (!uploaded && read_text(remembered + "/owner") == record) return 0;
    if (kind(destination) != Kind::missing) {
        // Also completes a publication interrupted before recording success.
        if (kind(destination) == Kind::dir && receipt(destination) && read_text(destination + SourceReceipt) == record)
            return remember_installed(remembered,record,err) ? 0 : -1;
        if (kind(destination) == Kind::dir && receipt(destination) && kind(destination + SourceReceipt) == Kind::missing) {
            if (progress) progress(ctx,archive);
            if (legacy_pack_matches(destination,entries,stop,ctx))
                return remember_installed(remembered,record,err) ? 0 : -1;
        }
        err.fail("A pack with this name already exists. Open Mod archives to review a replacement.");
        return -1;
    }
    if (progress) progress(ctx,archive);
    // Reuse the catalog for automatic imports. Reopening and checking the
    // same solid 7z three times wastes decompression work on the console.
    if (!inspect(data,archive,zip,entries,info,err,true)) return -1;
    if (info.previous) { err.fail("The destination changed. Open Mod archives to review a replacement."); return -1; }
    if (!commit_archive(data,archive,zip,entries,info,progress,ctx,message,room,stop)) return -1;
    return 1;
}

bool iz_modarchives_auto(const char *data,uint64_t program,void (*progress)(void*,const char*),void *ctx,char *message,size_t room) {
    if (message && room) message[0] = 0;
    if (!iz_modarchives_list(data,message,room)) return false;
    unsigned installed = 0, failed = 0;
    std::string first_error;
    for (size_t i = 0; i < inbox.size(); ++i) {
        char why[256] = "";
        const int result = iz_modarchive_auto(data,inbox[i].c_str(),program,false,nullptr,progress,ctx,why,sizeof why);
        if (result < 0) {
            if (!failed++) first_error = inbox[i] + ": " + why;
            inbox_status[i] = why;
        } else {
            installed += result;
            inbox_status[i] = result ? "Installed. Choose it in Mods to enable." : "Previously installed. Reinstall is optional.";
        }
    }
    if (message && room) {
        if (failed) std::snprintf(message,room,"%u installed; %u need attention. %s",installed,failed,first_error.c_str());
        else if (installed) std::snprintf(message,room,"%u mods installed. Choose which to enable.",installed);
    }
    return true;
}

#include "moddelete.inc"
