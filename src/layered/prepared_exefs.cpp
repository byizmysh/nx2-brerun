#include "bridge.h"
#include "prepared_state.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#ifdef __SWITCH__
extern "C" {
#include <switch/crypto/sha256.h>
}
#else
#include <openssl/evp.h>
#endif

namespace {

// V2 readiness stays byte-for-byte unchanged so older launchers can still see
// these folders. The info field advertises this separate, bounded receipt.
constexpr std::size_t kInventoryLimit = 64 * 1024;
constexpr std::size_t kInfoLimit = 8 * 1024;
constexpr std::size_t kHashBytes = 32;

struct Records {
    bool inventory{}, content{};
};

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

bool advertised_records(const std::string& info, Records& records) {
    records = {};
    std::size_t at = 0;
    while (at < info.size()) {
        const std::size_t end = info.find('\n', at);
        const std::size_t next = end == std::string::npos ? info.size() : end + 1;
        const std::string_view line(info.data() + at, next - at);
        if (line.starts_with("exefs_inventory=")) {
            if (records.inventory || line != IZ_PREPARE_EXEFS_INVENTORY_FIELD) return false;
            records.inventory = true;
        } else if (line.starts_with("exefs_content=")) {
            if (records.content || line != IZ_PREPARE_EXEFS_CONTENT_FIELD) return false;
            records.content = true;
        }
        at = next;
    }
    return !records.content || records.inventory;
}

uint64_t inventory_info_hash(const std::string& info) {
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned char c : info) { hash ^= c; hash *= UINT64_C(1099511628211); }
    return hash;
}

void append_hex(std::string& text, const void* data, std::size_t size) {
    constexpr char hex[] = "0123456789abcdef";
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < size; ++i) {
        text += hex[bytes[i] >> 4];
        text += hex[bytes[i] & 15];
    }
}

bool same_file(const struct stat& a, const struct stat& b) {
    return S_ISREG(b.st_mode) && a.st_dev == b.st_dev && a.st_ino == b.st_ino &&
        a.st_size == b.st_size && a.st_mtime == b.st_mtime && a.st_ctime == b.st_ctime;
}

bool hash_exefs_file(const std::string& path, const struct stat& expected,
                     std::vector<unsigned char>& read_buffer, unsigned char hash[kHashBytes]) {
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat status{};
    bool ok = !fstat(fd, &status) && same_file(expected, status);
#ifdef __SWITCH__
    Sha256Context sha;
    sha256ContextCreate(&sha);
#else
    EVP_MD_CTX* sha = EVP_MD_CTX_new();
    ok = ok && sha && EVP_DigestInit_ex(sha, EVP_sha256(), nullptr) == 1;
#endif
    uint64_t remaining = static_cast<uint64_t>(expected.st_size);
    while (ok && remaining) {
        const size_t want = std::min<uint64_t>(remaining, read_buffer.size());
        const ssize_t n = read(fd, read_buffer.data(), want);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; break; }
#ifdef __SWITCH__
        sha256ContextUpdate(&sha, read_buffer.data(), static_cast<size_t>(n));
#else
        ok = EVP_DigestUpdate(sha, read_buffer.data(), static_cast<size_t>(n)) == 1;
#endif
        remaining -= static_cast<uint64_t>(n);
    }
    char extra;
    ok = ok && read(fd, &extra, 1) == 0 && !fstat(fd, &status) && same_file(expected, status);
    if (close(fd)) ok = false;
#ifdef __SWITCH__
    if (ok) sha256ContextGetHash(&sha, hash);
#else
    unsigned size = 0;
    ok = ok && EVP_DigestFinal_ex(sha, hash, &size) == 1 && size == kHashBytes;
    EVP_MD_CTX_free(sha);
#endif
    return ok;
}

bool inventory_contents(const std::string& root, const std::string& info, std::string& inventory,
                        std::string* content) {
    const std::string exefs = root + "/exefs";
    struct stat folder{};
    if (lstat(exefs.c_str(), &folder) || !S_ISDIR(folder.st_mode)) return false;
    DIR* dir = opendir(exefs.c_str());
    if (!dir) return false;
    std::map<std::string, struct stat> files;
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
        files.emplace(name, st);
    }
    if (closedir(dir)) ok = false;
    if (!ok || !main) return false;
    char head[80];
    std::snprintf(head, sizeof head, "NX2-BRERUN-EXEFS-V1\ninfo=%016llx\ncount=%zu\n",
                  static_cast<unsigned long long>(inventory_info_hash(info)), files.size());
    inventory = head;
    std::vector<unsigned char> buffer(content ? 64 * 1024 : 0);
    if (content) {
        unsigned char hash[kHashBytes];
#ifdef __SWITCH__
        sha256CalculateHash(hash, info.data(), info.size());
#else
        unsigned size = 0;
        if (EVP_Digest(info.data(), info.size(), hash, &size, EVP_sha256(), nullptr) != 1 || size != sizeof hash)
            return false;
#endif
        *content = "NX2-BRERUN-EXEFS-CONTENT-V1\ninfo=";
        append_hex(*content, hash, sizeof hash);
        *content += "\ncount=" + std::to_string(files.size()) + '\n';
    }
    for (const auto& [name, status] : files) {
        append_hex(inventory, name.data(), name.size());
        inventory += '=';
        inventory += std::to_string(status.st_size);
        inventory += '\n';
        if (inventory.size() > kInventoryLimit) return false;
        if (content) {
            unsigned char hash[kHashBytes];
            if (!hash_exefs_file(exefs + '/' + name, status, buffer, hash)) return false;
            append_hex(*content, name.data(), name.size());
            *content += '=';
            append_hex(*content, hash, sizeof hash);
            *content += '\n';
            if (content->size() > kInventoryLimit) return false;
        }
    }
    return true;
}

bool write_record(const std::string& path, int flags, std::string_view data) {
    const int fd = open(path.c_str(), O_WRONLY | O_NOFOLLOW | flags, 0600);
    if (fd < 0) return false;
    struct stat status{};
    bool ok = !fstat(fd, &status) && S_ISREG(status.st_mode);
    while (ok && !data.empty()) {
        const ssize_t n = write(fd, data.data(), data.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; break; }
        data.remove_prefix(static_cast<std::size_t>(n));
    }
    const bool synced = ok && !fsync(fd);
    return !close(fd) && synced;
}

bool exists_or_unreadable(const std::string& path) {
    struct stat status{};
    return !lstat(path.c_str(), &status) || errno != ENOENT;
}

}

extern "C" bool iz_layered_inventory_publish(const char* path, char* error, size_t error_size) {
    const std::string root(path ? path : "");
    const std::string info_path = root + "/info.txt";
    std::string info, receipt, content;
    Records records;
    const bool ok = !root.empty() && read_bounded_regular(info_path, kInfoLimit, info) &&
        !info.empty() && info.back() == '\n' &&
        advertised_records(info, records) && !records.inventory &&
        write_record(info_path, O_APPEND, IZ_PREPARE_EXEFS_INVENTORY_FIELD IZ_PREPARE_EXEFS_CONTENT_FIELD) &&
        read_bounded_regular(info_path, kInfoLimit, info) &&
        advertised_records(info, records) && records.inventory && records.content &&
        inventory_contents(root, info, receipt, &content) &&
        write_record(root + "/" IZ_PREPARE_EXEFS_INVENTORY_NAME, O_CREAT | O_EXCL, receipt) &&
        write_record(root + "/" IZ_PREPARE_EXEFS_CONTENT_NAME, O_CREAT | O_EXCL, content);
    if (!ok && error && error_size)
        std::snprintf(error, error_size, "Could not record the prepared game's ExeFS inventory.");
    return ok;
}

extern "C" bool iz_layered_inventory_verify(const char* path, char* error, size_t error_size) {
    const std::string root(path ? path : "");
    const std::string receipt_path = root + "/" IZ_PREPARE_EXEFS_INVENTORY_NAME;
    const std::string info_path = root + "/info.txt";
    const std::string content_path = root + "/" IZ_PREPARE_EXEFS_CONTENT_NAME;
    std::string info, recorded, actual, recorded_content, actual_content;
    Records records;
    const bool receipt_exists = exists_or_unreadable(receipt_path);
    const bool content_exists = exists_or_unreadable(content_path);
    bool ok = !root.empty();
    if (ok && read_bounded_regular(info_path, kInfoLimit, info))
        ok = advertised_records(info, records);
    else if (receipt_exists || content_exists) ok = false;
    if (ok && (records.inventory || receipt_exists || content_exists))
        ok = records.inventory && receipt_exists && content_exists == records.content &&
             read_bounded_regular(receipt_path, kInventoryLimit, recorded) &&
             (!records.content || read_bounded_regular(content_path, kInventoryLimit, recorded_content)) &&
             inventory_contents(root, info, actual, records.content ? &actual_content : nullptr) &&
             recorded == actual && recorded_content == actual_content;
    if (!ok && error && error_size)
        std::snprintf(error, error_size, "The prepared ExeFS or its inventory changed. Inspect the game files before launching.");
    return ok;
}
