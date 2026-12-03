#include "bridge.h"
#include "prepared_state.h"

#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace {

// V2 readiness stays byte-for-byte unchanged so older launchers can still see
// these folders. The info field advertises this separate, bounded receipt.
constexpr std::size_t kInventoryLimit = 64 * 1024;
constexpr std::size_t kInfoLimit = 8 * 1024;

bool read_bounded_regular(const std::string& path, std::size_t limit, std::string& data) {
    struct stat before{}, after{};
    if (lstat(path.c_str(), &before) || !S_ISREG(before.st_mode) ||
        before.st_size < 0 || static_cast<uint64_t>(before.st_size) > limit) return false;
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    bool ok = !fstat(fd, &after) && S_ISREG(after.st_mode) &&
        before.st_dev == after.st_dev && before.st_ino == after.st_ino && before.st_size == after.st_size;
    data.clear();
    if (ok) {
        data.resize(static_cast<std::size_t>(before.st_size));
        std::size_t at = 0;
        while (at < data.size()) {
            const ssize_t n = read(fd, data.data() + at, data.size() - at);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { ok = false; break; }
            at += static_cast<std::size_t>(n);
        }
        char extra;
        if (ok && read(fd, &extra, 1) != 0) ok = false;
    }
    if (close(fd)) ok = false;
    return ok;
}

bool inventory_advertised(const std::string& info, bool& advertised) {
    advertised = false;
    std::size_t at = 0;
    while (at < info.size()) {
        const std::size_t end = info.find('\n', at);
        if (end == std::string::npos)
            return !std::string_view(info.data() + at, info.size() - at).starts_with("exefs_inventory=");
        const std::string_view line(info.data() + at, end - at + 1);
        if (line.starts_with("exefs_inventory=")) {
            if (advertised || line != IZ_PREPARE_EXEFS_INVENTORY_FIELD) return false;
            advertised = true;
        }
        at = end + 1;
    }
    return true;
}

uint64_t inventory_info_hash(const std::string& info) {
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned char c : info) { hash ^= c; hash *= UINT64_C(1099511628211); }
    return hash;
}

bool inventory_contents(const std::string& root, const std::string& info, std::string& inventory) {
    const std::string exefs = root + "/exefs";
    struct stat folder{};
    if (lstat(exefs.c_str(), &folder) || !S_ISDIR(folder.st_mode)) return false;
    DIR* dir = opendir(exefs.c_str());
    if (!dir) return false;
    std::map<std::string, uint64_t> files;
    bool ok = true, main = false;
    for (;;) {
        errno = 0;
        const dirent* row = readdir(dir);
        if (!row) { if (errno) ok = false; break; }
        const std::string name(row->d_name);
        if (name == "." || name == "..") continue;
        if (name.empty() || name.size() > 255 || files.size() >= 64) { ok = false; break; }
        struct stat st{};
        if (lstat((exefs + "/" + name).c_str(), &st) || !S_ISREG(st.st_mode) || st.st_size < 0) {
            ok = false; break;
        }
        main |= name == "main" && st.st_size > 0;
        files.emplace(name, static_cast<uint64_t>(st.st_size));
    }
    if (closedir(dir)) ok = false;
    if (!ok || !main) return false;
    char head[80];
    std::snprintf(head, sizeof head, "NX2-BRERUN-EXEFS-V1\ninfo=%016llx\ncount=%zu\n",
                  static_cast<unsigned long long>(inventory_info_hash(info)), files.size());
    inventory = head;
    constexpr char hex[] = "0123456789abcdef";
    for (const auto& [name, size] : files) {
        for (unsigned char c : name) {
            inventory += hex[c >> 4];
            inventory += hex[c & 15];
        }
        inventory += '=';
        inventory += std::to_string(size);
        inventory += '\n';
        if (inventory.size() > kInventoryLimit) return false;
    }
    return true;
}

}

extern "C" bool iz_layered_inventory_publish(const char* path, char* error, size_t error_size) {
    const std::string root(path ? path : "");
    const std::string info_path = root + "/info.txt";
    std::string info, receipt;
    bool advertised = false;
    bool ok = !root.empty() && read_bounded_regular(info_path, kInfoLimit, info) &&
        !info.empty() && info.back() == '\n' &&
        inventory_advertised(info, advertised) && !advertised;
    if (ok) {
        const int fd = open(info_path.c_str(), O_WRONLY | O_APPEND | O_NOFOLLOW);
        struct stat st{};
        ok = fd >= 0 && !fstat(fd, &st) && S_ISREG(st.st_mode);
        if (ok) {
            const char* field = IZ_PREPARE_EXEFS_INVENTORY_FIELD;
            std::size_t left = sizeof(IZ_PREPARE_EXEFS_INVENTORY_FIELD) - 1;
            while (left) {
                const ssize_t n = write(fd, field, left);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) { ok = false; break; }
                field += n;
                left -= static_cast<std::size_t>(n);
            }
            if (ok && fsync(fd)) ok = false;
        }
        if (fd >= 0 && close(fd)) ok = false;
    }
    if (ok) ok = read_bounded_regular(info_path, kInfoLimit, info) &&
                 inventory_advertised(info, advertised) && advertised &&
                 inventory_contents(root, info, receipt);
    if (ok) {
        const std::string receipt_path = root + "/" IZ_PREPARE_EXEFS_INVENTORY_NAME;
        const int fd = open(receipt_path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        ok = fd >= 0;
        if (ok) {
            const char* data = receipt.data();
            std::size_t left = receipt.size();
            while (left) {
                const ssize_t n = write(fd, data, left);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) { ok = false; break; }
                data += n;
                left -= static_cast<std::size_t>(n);
            }
            if (ok && fsync(fd)) ok = false;
        }
        if (fd >= 0 && close(fd)) ok = false;
    }
    if (!ok && error && error_size)
        std::snprintf(error, error_size, "Could not record the prepared game's ExeFS inventory.");
    return ok;
}

extern "C" bool iz_layered_inventory_verify(const char* path, char* error, size_t error_size) {
    const std::string root(path ? path : "");
    const std::string receipt_path = root + "/" IZ_PREPARE_EXEFS_INVENTORY_NAME;
    const std::string info_path = root + "/info.txt";
    std::string info, recorded, actual;
    bool advertised = false;
    bool receipt_exists = false;
    struct stat st{};
    if (!lstat(receipt_path.c_str(), &st)) receipt_exists = true;
    else if (errno != ENOENT) receipt_exists = true;
    bool ok = !root.empty();
    if (ok && read_bounded_regular(info_path, kInfoLimit, info))
        ok = inventory_advertised(info, advertised);
    else if (receipt_exists) ok = false;
    if (ok && (advertised || receipt_exists))
        ok = advertised && receipt_exists && read_bounded_regular(receipt_path, kInventoryLimit, recorded) &&
             inventory_contents(root, info, actual) && recorded == actual;
    if (!ok && error && error_size)
        std::snprintf(error, error_size, "The prepared ExeFS or its inventory changed. Inspect the game files before launching.");
    return ok;
}
