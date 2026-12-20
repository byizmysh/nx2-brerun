// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#include <linux/fs.h>
#endif
namespace brerun_resources {
inline std::string fold(std::string name) {
    for (char &c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return name;
}
inline bool utf8(const std::string &s) {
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
inline bool component(const std::string &s) {
    if (s.empty() || s.size() > 200 || s.front() == '.' || s.back() == ' ' || s.back() == '.' ||
        s.find_first_of("\\/:*?\"<>|") != std::string::npos || !utf8(s)) return false;
    for (unsigned char c : s) if (c < 32 || c == 127) return false;
    const auto base = fold(s.substr(0, s.find('.')));
    return base != "con" && base != "nul" && base != "prn" && base != "aux" &&
        !(base.size() == 4 && (base.substr(0, 3) == "com" || base.substr(0, 3) == "lpt") &&
          base[3] >= '0' && base[3] <= '9');
}
inline bool safe_path(const std::string &s) {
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
inline Kind kind(const std::string &path) {
    struct stat s{};
    if (lstat(path.c_str(), &s)) return errno == ENOENT ? Kind::missing : Kind::error;
    return S_ISDIR(s.st_mode) ? Kind::dir : S_ISREG(s.st_mode) ? Kind::file : Kind::other;
}
inline bool ensure(const std::string &p) { return !mkdir(p.c_str(), 0777) || (errno == EEXIST && kind(p) == Kind::dir); }
inline bool move_new(const std::string &from, const std::string &to) {
#if defined(__linux__) && defined(SYS_renameat2)
    if (!syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE)) return true;
    if (errno != ENOSYS && errno != EINVAL) return false;
#endif
    return kind(to) == Kind::missing && !rename(from.c_str(), to.c_str());
}
inline bool card_spelling(const std::string &parent, const std::string &leaf) {
    if (kind(parent) == Kind::missing) return true;
    DIR *d = opendir(parent.c_str());
    if (!d) return false;
    bool ok = true, exact = false;
    for (;;) {
        errno = 0;
        const dirent *entry = readdir(d);
        if (!entry) { ok = !errno; break; }
        if (leaf == entry->d_name) { exact = true; continue; }
        if (fold(leaf) == fold(entry->d_name)) { ok = false; break; }
    }
    return !closedir(d) && ok && (exact || kind(parent + "/" + leaf) == Kind::missing);
}
inline bool write_all(int fd, const void *buf, size_t size) {
    const auto *p = static_cast<const unsigned char *>(buf);
    unsigned interrupted = 0;
    while (size) {
        const auto written = write(fd, p, size);
        if (written < 0 && errno == EINTR && interrupted++ < 8) continue;
        if (written <= 0 || static_cast<size_t>(written) > size) return false;
        interrupted = 0;
        p += written; size -= static_cast<size_t>(written);
    }
    return true;
}
inline bool create_text(const std::string &path, const std::string &s) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return false;
    const bool ok = write_all(fd, s.data(), s.size()) && !fsync(fd);
    return !close(fd) && ok;
}
inline std::string read_text(const std::string &path) {
    if (kind(path) != Kind::file) return {};
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    char bytes[256];
    const auto n = std::fread(bytes, 1, sizeof bytes, f);
    const bool ok = n < sizeof bytes && !std::ferror(f);
    std::fclose(f);
    return ok ? std::string(bytes,n) : std::string();
}

enum class OwnerMarker { complete, foreign, write_failed };

// Resume only an empty directory or a directory containing just the marker.
// Existing data and any marker with unexpected bytes remain untouched.
inline OwnerMarker resume_owner_marker(const std::string &directory, const std::string &expected) {
    if (kind(directory) != Kind::dir) return OwnerMarker::foreign;
    const std::string path = directory + "/owner";
    const Kind type = kind(path);
    if (type != Kind::missing && type != Kind::file) return OwnerMarker::foreign;
    DIR *dir = opendir(directory.c_str());
    if (!dir) return OwnerMarker::foreign;
    bool owner_only = true;
    for (;;) {
        errno = 0;
        const dirent *entry = readdir(dir);
        if (!entry) { owner_only = errno == 0; break; }
        const std::string name = entry->d_name;
        if (name != "." && name != ".." && name != "owner") { owner_only = false; break; }
    }
    if (closedir(dir) || !owner_only) return OwnerMarker::foreign;

    int flags = O_RDWR | O_CREAT;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(path.c_str(), flags, 0666);
    if (fd < 0) return OwnerMarker::write_failed;
    struct stat status{};
    std::string prefix(expected.size() + 1, '\0');
    const bool regular = !fstat(fd, &status) && S_ISREG(status.st_mode) && status.st_nlink == 1;
    const ssize_t count = regular ? read(fd, prefix.data(), prefix.size()) : -1;
    if (count < 0 || count != status.st_size || static_cast<size_t>(count) > expected.size() ||
        expected.compare(0, static_cast<size_t>(count), prefix.data(), static_cast<size_t>(count))) {
        close(fd);
        return OwnerMarker::foreign;
    }
    // A failed write leaves a prefix that can be checked and completed again.
    const size_t written = static_cast<size_t>(count);
    const bool saved = write_all(fd, expected.data() + written, expected.size() - written) && !fsync(fd);
    if (close(fd) || !saved) return OwnerMarker::write_failed;
    return read_text(path) == expected ? OwnerMarker::complete : OwnerMarker::foreign;
}

inline std::string hex(uint64_t value) {
    char bytes[17];
    std::snprintf(bytes, sizeof bytes, "%016llx", static_cast<unsigned long long>(value));
    return bytes;
}
inline bool parse_id(const std::string &s, uint64_t &id) {
    if (s.size() != 16) return false;
    id = 0;
    for (char c : s) {
        unsigned digit = c >= '0' && c <= '9' ? c-'0' : c >= 'a' && c <= 'f' ? c-'a'+10 : 16;
        if (digit > 15) return false;
        id = (id << 4) + digit;
    }
    return true;
}
inline bool remove_owned(const std::string &root, unsigned depth=0) {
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
inline bool code_signature(const unsigned char *p, size_t n) {
    for (const char *marker : {"NSO0","KIP1","NSP0","PATCH","IPS32","BPS1","\x7f""ELF","\0asm"}) {
        const size_t len = marker[0] ? std::strlen(marker) : 4;
        if (n >= len && !std::memcmp(p,marker,len)) return true;
    }
    return (n >= 2 && p[0] == 'M' && p[1] == 'Z') || (n >= 20 && !std::memcmp(p + 16,"NRO0",4));
}
} // namespace brerun_resources
