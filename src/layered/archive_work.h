#ifndef IZ_LAYERED_ARCHIVE_WORK_H
#define IZ_LAYERED_ARCHIVE_WORK_H

#include "nup_work.h"
#include "../switch_archive.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <vector>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace IzArchiveWork {

constexpr char leaf[] = ".brerun-archive-intent";
constexpr char magic[] = "BreRun archive work 1";

struct Identity {
    uint64_t size, layout;
    std::array<unsigned char, 32> sampled;
};

struct Receipt {
    char magic[24], destination[512], source[512], update[512];
    uint64_t title;
    Identity base, patch;
    unsigned char digest[32];
};

inline bool identify(IzSwitchArchive* archive, Identity& identity) {
    identity = {};
    if (!archive) return false;
    identity.size = iz_archive_size(archive);
    identity.layout = iz_archive_layout_stamp(archive);
    const unsigned parts = iz_archive_part_count(archive);
    std::vector<std::array<unsigned char, 32>> samples;
    std::array<unsigned char, 4096> block;
    uint64_t start = 0;
    for (unsigned part = 0; part < parts; ++part) {
        const uint64_t end = iz_archive_part_end(archive, part);
        if (end <= start) return false;
        const size_t size = std::min<uint64_t>(end - start, block.size());
        const uint64_t extent = end - start - size;
        for (const uint64_t offset : {start, start + extent / 2, end - size}) {
            if (!iz_archive_read(archive, offset, block.data(), size)) return false;
            samples.emplace_back();
            IzNupWork::hash(block.data(), size, samples.back().data());
        }
        start = end;
    }
    if (samples.empty() || start != identity.size) return false;
    IzNupWork::hash(samples.data(), samples.size() * sizeof samples.front(), identity.sampled.data());
    return true;
}

inline bool same(const Identity& a, const Identity& b) {
    return a.size == b.size && a.layout == b.layout && a.sampled == b.sampled;
}

inline std::string prefix(const std::string& destination) {
    return IzNupWork::prefix(destination, "archive");
}

inline bool make(const std::string& into, const std::string& base, const std::string& update,
                 uint64_t title, IzSwitchArchive* input, IzSwitchArchive* patch, Receipt& receipt) {
    receipt = {};
    if (!title || into.empty() || into.size() >= sizeof receipt.destination ||
        base.empty() || base.size() >= sizeof receipt.source || update.size() >= sizeof receipt.update ||
        !identify(input, receipt.base) || (!update.empty() && !identify(patch, receipt.patch))) return false;
    std::memcpy(receipt.magic, magic, sizeof magic);
    std::memcpy(receipt.destination, into.c_str(), into.size() + 1);
    std::memcpy(receipt.source, base.c_str(), base.size() + 1);
    std::memcpy(receipt.update, update.c_str(), update.size() + 1);
    receipt.title = title;
    IzNupWork::hash(&receipt, offsetof(Receipt, digest), receipt.digest);
    return true;
}

inline bool read_receipt(const std::string& folder, Receipt& seen) {
    struct stat status{};
    const std::string path = folder + '/' + leaf;
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    const bool type_ok = !fstat(fd, &status) && S_ISREG(status.st_mode) && status.st_size == sizeof seen;
    unsigned char* dest = reinterpret_cast<unsigned char*>(&seen);
    size_t read_bytes = 0;
    while (type_ok && read_bytes < sizeof seen) {
        const ssize_t n = read(fd, dest + read_bytes, sizeof seen - read_bytes);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        read_bytes += static_cast<size_t>(n);
    }
    char extra;
    const bool exact = read_bytes == sizeof seen && read(fd, &extra, 1) == 0;
    return !close(fd) && exact;
}

inline bool matches(const std::string& folder, const Receipt& wanted) {
    Receipt seen{};
    return read_receipt(folder, seen) && !std::memcmp(&seen, &wanted, sizeof seen);
}

} // namespace IzArchiveWork
#endif
