#ifndef IZ_LAYERED_NUP_WORK_H
#define IZ_LAYERED_NUP_WORK_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#ifdef __SWITCH__
extern "C" {
#include <switch/crypto/sha256.h>
}
#else
#include <openssl/sha.h>
#endif

namespace IzNupWork {

constexpr char receipt_name[] = ".brerun-nup-intent";
constexpr char magic[] = "BreRun NUP work 1";

struct Receipt {
    char magic[24];
    char destination[512];
    char source[768];
    uint64_t title;
    uint64_t bytes;
    unsigned char digest[32];
};

inline void hash(const void *source, size_t size, unsigned char digest[32]) {
#ifdef __SWITCH__
    sha256CalculateHash(digest, source, size);
#else
    SHA256(static_cast<const unsigned char *>(source), size, digest);
#endif
}

inline std::string prefix(const std::string& destination, const char* type = "nup") {
    unsigned char digest[32];
    hash(destination.data(), destination.size(), digest);
    char name[64];
    std::snprintf(name, sizeof name, ".unpacking-%s-%02x%02x%02x%02x%02x%02x%02x%02x-",
                  type, digest[0], digest[1], digest[2], digest[3], digest[4], digest[5], digest[6], digest[7]);
    return name;
}

inline bool make(const std::string& destination, const std::string& source,
                 uint64_t title, uint64_t bytes, Receipt& result) {
    if (destination.empty() || destination.size() >= sizeof result.destination ||
        source.empty() || source.size() >= sizeof result.source || !title || !bytes) return false;
    result = {};
    std::memcpy(result.magic, magic, sizeof magic);
    std::memcpy(result.destination, destination.c_str(), destination.size() + 1);
    std::memcpy(result.source, source.c_str(), source.size() + 1);
    result.title = title;
    result.bytes = bytes;
    hash(&result, offsetof(Receipt, digest), result.digest);
    return true;
}

inline bool valid(const Receipt& receipt, const std::string& destination) {
    if (std::memcmp(receipt.magic, magic, sizeof magic) ||
        ::strnlen(receipt.destination, sizeof receipt.destination) >= sizeof receipt.destination ||
        ::strnlen(receipt.source, sizeof receipt.source) >= sizeof receipt.source ||
        destination != receipt.destination || !receipt.title || !receipt.bytes) return false;
    unsigned char digest[32];
    hash(&receipt, offsetof(Receipt, digest), digest);
    return !std::memcmp(digest, receipt.digest, sizeof digest);
}

} // namespace IzNupWork

#endif
