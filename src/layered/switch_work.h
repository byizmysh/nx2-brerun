#ifndef IZ_LAYERED_SWITCH_WORK_H
#define IZ_LAYERED_SWITCH_WORK_H

#include "nup_work.h"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace IzSwitchWork {

constexpr char leaf[] = ".brerun-switch-intent";
constexpr char magic[] = "BreRun Switch work 1";

struct Receipt {
    char magic[24], destination[256], imported[512];
    uint64_t title, image_size;
    unsigned char borrow, update_present, source_id[49], update_id[48], reserved[5];
    unsigned char digest[32];
};
static_assert(sizeof(Receipt) == offsetof(Receipt, digest) + 32);

inline std::string prefix(const std::string& destination) {
    unsigned char digest[32];
    IzNupWork::hash(destination.data(), destination.size(), digest);
    uint64_t key = 0;
    for (unsigned index = 0; index < 8; ++index) key |= uint64_t(digest[index]) << (8 * index);
    // The staged verifier accepts decimal suffixes only. A 20-digit key
    // starting with 9 cannot match an older u64 system-tick scratch name.
    char name[64];
    std::snprintf(name, sizeof name, ".nsz-preparing-9%019llu",
                  static_cast<unsigned long long>(key % UINT64_C(10000000000000000000)));
    return name;
}

inline bool identity(const std::string& path, unsigned char* bytes, size_t count, bool optional, bool& present) {
    present = false;
    struct stat before{}, after{};
    if (lstat(path.c_str(), &before)) return optional && errno == ENOENT;
    if (!S_ISREG(before.st_mode) || before.st_size != static_cast<off_t>(count)) return false;
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    bool ok = !fstat(fd, &after) && S_ISREG(after.st_mode) && after.st_size == before.st_size &&
              after.st_dev == before.st_dev && after.st_ino == before.st_ino;
    size_t read_bytes = 0;
    while (ok && read_bytes < count) {
        const ssize_t n = read(fd, bytes + read_bytes, count - read_bytes);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; break; }
        read_bytes += static_cast<size_t>(n);
    }
    unsigned char extra;
    if (ok) ok = !read(fd, &extra, 1);
    if (close(fd)) ok = false;
    present = ok;
    return ok;
}

inline bool make(const std::string& destination, const std::string& imported,
                 uint64_t title, uint64_t image_size, bool borrow, Receipt& result) {
    if (destination.empty() || destination.size() >= sizeof result.destination ||
        imported.empty() || imported.size() >= sizeof result.imported || !title || !image_size) return false;
    std::memset(&result, 0, sizeof result);
    std::memcpy(result.magic, magic, sizeof magic);
    std::memcpy(result.destination, destination.c_str(), destination.size() + 1);
    std::memcpy(result.imported, imported.c_str(), imported.size() + 1);
    result.title = title;
    result.image_size = image_size;
    result.borrow = borrow;
    bool source_present = false, update_present = false;
    if (!identity(imported + "/source.id", result.source_id, sizeof result.source_id, false, source_present) ||
        !source_present ||
        !identity(imported + "/update.id", result.update_id, sizeof result.update_id, true, update_present)) return false;
    result.update_present = update_present;
    IzNupWork::hash(&result, offsetof(Receipt, digest), result.digest);
    return true;
}

inline bool matches(const std::string& folder, const Receipt& wanted) {
    const std::string path = folder + '/' + leaf;
    struct stat before{}, after{};
    if (lstat(path.c_str(), &before) || !S_ISREG(before.st_mode) ||
        before.st_size != static_cast<off_t>(sizeof wanted)) return false;
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    bool ok = !fstat(fd, &after) && S_ISREG(after.st_mode) && after.st_size == before.st_size &&
              after.st_dev == before.st_dev && after.st_ino == before.st_ino;
    Receipt seen{};
    unsigned char* data = reinterpret_cast<unsigned char*>(&seen);
    size_t offset = 0;
    while (ok && offset < sizeof seen) {
        const ssize_t n = read(fd, data + offset, sizeof seen - offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; break; }
        offset += static_cast<size_t>(n);
    }
    unsigned char extra;
    if (ok) ok = !read(fd, &extra, 1);
    if (close(fd)) ok = false;
    return ok && offset == sizeof seen && !std::memcmp(&seen, &wanted, sizeof seen);
}

} // namespace IzSwitchWork
#endif
