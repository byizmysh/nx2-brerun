// SPDX-License-Identifier: GPL-2.0-or-later
#include "group.h"
#include "../../src/layered/resource_io.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <sys/statvfs.h>
#include <vector>
#ifdef __SWITCH__
extern "C" {
#include <switch/crypto/sha256.h>
#include <switch/runtime/devices/fs_dev.h>
#include <switch/runtime/diag.h>
#include <switch/arm/counter.h>
}
#else
#include <openssl/evp.h>
#include <time.h>
#endif

namespace {
using namespace brerun_resources;
using std::string;
using std::vector;
using Hash = std::array<unsigned char, 32>;
using Bytes = vector<unsigned char>;
constexpr size_t MaxFiles = 1024, MaxMeta = 1024 * 1024, MaxGenerations = 4096, Block = 64 * 1024;
constexpr char Signature[] = "BRGRP001", Gen[] = "gen-", Temp[] = ".pending-",
               Owner[] = "BreRun Profile Lab 1\n";
#ifdef PG_TEST
extern "C" void pg_checkpoint(const char *label);
extern "C" bool pg_simulate(const char *label);
#else
void pg_checkpoint(const char *) {}
bool pg_simulate(const char *) { return false; }
#endif
struct Sha {
#ifdef __SWITCH__
    Sha256Context h;
    Sha() { sha256ContextCreate(&h); }
    void add(const void *p, size_t n) { sha256ContextUpdate(&h, p, n); }
    bool finish(Hash &out) {
        sha256ContextGetHash(&h, out.data());
        return true;
    }
#else
    EVP_MD_CTX *h = EVP_MD_CTX_new();
    bool ok = h && EVP_DigestInit_ex(h, EVP_sha256(), nullptr);
    ~Sha() { EVP_MD_CTX_free(h); }
    void add(const void *p, size_t n) { ok = ok && EVP_DigestUpdate(h, p, n); }
    bool finish(Hash &out) {
        unsigned n;
        return ok && EVP_DigestFinal_ex(h, out.data(), &n) && n == 32;
    }
#endif
};
bool sum(const unsigned char *p, size_t n, Hash &out) {
    Sha h;
    h.add(p, n);
    return h.finish(out);
}
struct Row {
    string name;
    uint64_t size;
    Hash hash;
};
void append(Bytes &b, uint64_t n, unsigned width) {
    while (width--) {
        b.push_back(n & 255);
        n >>= 8;
    }
}
bool take(const Bytes &b, size_t &at, unsigned width, uint64_t &n) {
    if (at > b.size() || width > b.size() - at) return false;
    n = 0;
    for (unsigned i = 0; i < width; ++i)
        n |= uint64_t(b[at++]) << (8 * i);
    return true;
}
bool logical(const string &s) {
    if (s.empty() || s.size() > 512 || !utf8(s)) return false;
    for (size_t i = 0;;) {
        size_t j = s.find('/', i);
        auto part = s.substr(i, j - i);
        if (part.empty() || part == "." || part == ".." || part.size() > 255 ||
            part.find_first_of("\\:") != string::npos)
            return false;
        for (unsigned char c : part)
            if (c < 32 || c == 127) return false;
        if (j == string::npos) return true;
        i = j + 1;
    }
}
bool insert_path(std::set<string> &names, std::set<string> &directories, const string &path) {
    string folded = fold(path);
    if (!logical(path) || directories.count(folded) || !names.insert(folded).second) return false;
    for (size_t n = folded.find('/'); n != string::npos; n = folded.find('/', n + 1)) {
        auto parent = folded.substr(0, n);
        if (names.count(parent)) return false;
        directories.insert(std::move(parent));
    }
    return true;
}
string file_name(size_t n) {
    char s[9];
    std::snprintf(s, sizeof s, "%04x.bin", unsigned(n));
    return s;
}
string generation_dir(const string &root, uint64_t n) { return root + "/" + Gen + hex(n); }
bool barrier(const string &folder) {
#ifdef __SWITCH__
    (void)folder;
    return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
#else
    int fd = open(folder.c_str(), O_RDONLY | O_DIRECTORY);
    if (fd < 0) return false;
    bool ok = !fsync(fd);
    return !close(fd) && ok;
#endif
}
bool entries(const string &path, vector<string> &names, size_t max = MaxGenerations) {
    if (kind(path) != Kind::dir) return false;
    DIR *d = opendir(path.c_str());
    if (!d) return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        auto e = readdir(d);
        if (!e) {
            ok = !errno;
            break;
        }
        if (!std::strcmp(e->d_name, ".") || !std::strcmp(e->d_name, "..")) continue;
        if (names.size() >= max) {
            ok = false;
            break;
        }
        names.emplace_back(e->d_name);
    }
    return !closedir(d) && ok;
}
bool exact_file(const string &p, uint64_t size) {
    struct stat s{};
    return !lstat(p.c_str(), &s) && S_ISREG(s.st_mode) && s.st_size >= 0 && uint64_t(s.st_size) == size;
}
bool read_row(const string &path, const Row &row, Bytes &block, unsigned char *out = nullptr) {
    if (!exact_file(path, row.size)) return false;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    Sha h;
    bool ok = true;
    for (uint64_t at = 0; at < row.size;) {
        size_t n = std::min<uint64_t>(block.size(), row.size - at);
        if (std::fread(block.data(), 1, n, f) != n) {
            ok = false;
            break;
        }
        h.add(block.data(), n);
        if (out) std::memcpy(out + at, block.data(), n);
        at += n;
    }
    ok = ok && std::fgetc(f) == EOF && !std::ferror(f);
    Hash hash{};
    return !std::fclose(f) && ok && h.finish(hash) && hash == row.hash;
}
bool parse(const string &dir, uint64_t generation, vector<Row> &rows, Hash &identity) {
    if (kind(dir) != Kind::dir || read_text(dir + "/owner") != Owner) return false;
    const auto path = dir + "/manifest";
    struct stat st{};
    if (lstat(path.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_size < 52 || st.st_size > int64_t(MaxMeta))
        return false;
    Bytes b(st.st_size);
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    bool ok = std::fread(b.data(), 1, b.size(), f) == b.size() && std::fgetc(f) == EOF && !std::ferror(f);
    if (std::fclose(f) || !ok || !sum(b.data(), b.size() - 32, identity) ||
        std::memcmp(b.data() + b.size() - 32, identity.data(), 32) || std::memcmp(b.data(), Signature, 8))
        return false;
    b.resize(b.size() - 32);
    size_t at = 8;
    uint64_t seq, count;
    if (!take(b, at, 8, seq) || seq != generation || !take(b, at, 4, count) || count > MaxFiles) return false;
    std::set<string> names, directories;
    for (size_t i = 0; i < count; ++i) {
        Row row{};
        uint64_t n;
        if (!take(b, at, 2, n) || !take(b, at, 8, row.size) || row.size > UINT32_MAX ||
            b.size() - at < 32 + n)
            return false;
        std::memcpy(row.hash.data(), b.data() + at, 32);
        at += 32;
        row.name.assign(reinterpret_cast<const char *>(b.data() + at), n);
        at += n;
        if (!insert_path(names, directories, row.name)) return false;
        rows.push_back(std::move(row));
    }
    if (at != b.size()) return false;
    vector<string> actual;
    if (!entries(dir, actual, MaxFiles + 2) || actual.size() != rows.size() + 2) return false;
    Bytes block(Block);
    for (size_t i = 0; i < rows.size(); ++i)
        if (!read_row(dir + "/" + file_name(i), rows[i], block)) return false;
    return true;
}
bool generations(const string &root, vector<uint64_t> &seq, vector<string> *all = nullptr) {
    vector<string> names;
    if (!entries(root, names)) return false;
    for (const auto &n : names) {
        uint64_t id;
        if (n.compare(0, 4, Gen) == 0 && parse_id(n.substr(4), id) && id) seq.push_back(id);
    }
    std::sort(seq.begin(), seq.end(), std::greater<uint64_t>());
    if (all) all->swap(names);
    return true;
}
bool make_work(const string &root, string &path) {
    static std::atomic<uint64_t> serial{1};
#ifdef __SWITCH__
    uint64_t seed = armGetSystemTick();
#else
    struct timespec time{};
    clock_gettime(CLOCK_MONOTONIC, &time);
    uint64_t seed = (uint64_t(getpid()) << 32) ^ uint64_t(time.tv_nsec) ^ (uint64_t(time.tv_sec) << 20);
#endif
    for (unsigned i = 0; i < 32; ++i) {
        path = root + "/" + Temp + hex(seed + serial.fetch_add(1));
        if (!mkdir(path.c_str(), 0700)) return true;
        if (errno != EEXIST) return false;
    }
    return false;
}
bool reclaim(const string &dir) {
    vector<string> names;
    if (!entries(dir, names, MaxFiles + 2)) return false;
    if (names.empty()) return !rmdir(dir.c_str());
    if (read_text(dir + "/owner") != Owner) return false;
    for (const auto &n : names) {
        if (n != "manifest" && n != "owner" &&
            (n.size() != 8 || n.substr(4) != ".bin" ||
             n.substr(0, 4).find_first_not_of("0123456789abcdef") != string::npos))
            return false;
        if (kind(dir + "/" + n) != Kind::file) return false;
    }
    // With exclusive access callers can resume reclamation after a failed unlink.
    for (const auto &n : names) {
        if (n == "owner") continue;
        if (unlink((dir + "/" + n).c_str())) return false;
        pg_checkpoint("reclaim-unlink");
    }
    return !unlink((dir + "/owner").c_str()) && !rmdir(dir.c_str());
}
bool space_for(const string &root, const PgFile *files, size_t count) {
    struct statvfs v{};
    if (pg_simulate("no-space") || statvfs(root.c_str(), &v)) return false;
    uint64_t block = v.f_frsize ? v.f_frsize : v.f_bsize;
    if (!block || block > UINT32_MAX) return false;
    uint64_t units = 4, meta = 52;
    for (size_t i = 0; i < count; ++i) {
        units += (files[i].size + block - 1) / block;
        meta += 42 + std::strlen(files[i].path);
    }
    units += (meta + block - 1) / block;
    return units <= v.f_bavail;
}
bool save_bytes(const string &path, const PgFile &file, Bytes &buf, Hash &hash) {
    int fd = open(path.c_str(), O_WRONLY | O_EXCL | O_CREAT, 0600);
    if (fd < 0) return false;
    Sha sha;
    bool ok = true;
    for (uint64_t at = 0; at < file.size;) {
        size_t n = std::min<uint64_t>(buf.size(), file.size - at);
        pg_checkpoint("before-write");
        if (!file.read(file.context, at, buf.data(), n) || pg_simulate("write-error") ||
            !write_all(fd, buf.data(), n)) {
            ok = false;
            break;
        }
        pg_checkpoint("after-write");
        sha.add(buf.data(), n);
        at += n;
    }
    if (ok) ok = !fsync(fd) && sha.finish(hash);
    pg_checkpoint("file-sync");
    return !close(fd) && ok;
}
} // namespace

struct PgView {
    string root;
    uint64_t sequence = 0, maximum = 0;
    Hash identity{};
    vector<Row> rows;
};

PgResult pg_open(const char *root, PgView **view) {
    if (!root || !view || !*root || std::strlen(root) > 600) return PG_INVALID;
    *view = nullptr;
    auto out = std::make_unique<PgView>();
    out->root = root;
    vector<uint64_t> seq;
    if (!generations(root, seq)) return PG_IO;
    if (!seq.empty()) {
        out->maximum = seq.front();
        for (uint64_t id : seq) {
            vector<Row> rows;
            Hash identity{};
            pg_checkpoint("recover-scan");
            if (parse(generation_dir(root, id), id, rows, identity)) {
                out->rows.swap(rows);
                out->sequence = id;
                out->identity = identity;
                pg_checkpoint("recover-selected");
                break;
            }
            pg_checkpoint("recover-rejected");
        }
        if (!out->sequence) return PG_INVALID;
    }
    *view = out.release();
    return PG_OK;
}
void pg_close(PgView *view) { delete view; }
uint64_t pg_generation(const PgView *v) { return v ? v->sequence : 0; }
bool pg_recovered_previous(const PgView *v) { return v && v->sequence != v->maximum; }
size_t pg_count(const PgView *v) { return v ? v->rows.size() : 0; }
const char *pg_path(const PgView *v, size_t i) {
    return v && i < v->rows.size() ? v->rows[i].name.c_str() : nullptr;
}
bool pg_file_size(const PgView *v, const char *name, uint64_t *size) {
    if (!v || !name || !size) return false;
    for (const auto &row : v->rows)
        if (row.name == name) {
            *size = row.size;
            return true;
        }
    return false;
}
bool pg_read(const PgView *v, const char *name, void *out, size_t cap) {
    if (!v || !name) return false;
    for (size_t i = 0; i < v->rows.size(); ++i)
        if (v->rows[i].name == name) {
            auto &row = v->rows[i];
            if (row.size > cap || (row.size && !out)) return false;
            Bytes buf(Block);
            return read_row(generation_dir(v->root, v->sequence) + "/" + file_name(i), row, buf,
                            static_cast<unsigned char *>(out));
        }
    return false;
}
PgResult pg_commit(const PgView *base, const PgFile *files, size_t count) {
    if (!base || (!files && count) || count > MaxFiles || base->maximum == UINT64_MAX) return PG_INVALID;
    std::set<string> names, dirs;
    for (size_t i = 0; i < count; ++i) {
        if (!files[i].path || (!files[i].read && files[i].size) || files[i].size > UINT32_MAX ||
            !insert_path(names, dirs, files[i].path))
            return PG_INVALID;
    }
    if (!space_for(base->root, files, count)) return PG_SPACE;
    string work;
    if (!make_work(base->root, work)) return PG_IO;
    struct Private {
        string path;
        ~Private() {
            if (!path.empty()) reclaim(path);
        }
    } pending{work};
    pg_checkpoint("stage-created");
    if (!create_text(work + "/owner", Owner)) return PG_IO;
    pg_checkpoint("owner-written");
    const uint64_t next = base->maximum + 1;
    Bytes manifest(Signature, Signature + 8), buf(Block);
    append(manifest, next, 8);
    append(manifest, count, 4);
    for (size_t i = 0; i < count; ++i) {
        auto &f = files[i];
        Hash digest{};
        auto n = std::strlen(f.path);
        if (!save_bytes(work + "/" + file_name(i), f, buf, digest)) return PG_IO;
        append(manifest, n, 2);
        append(manifest, f.size, 8);
        manifest.insert(manifest.end(), digest.begin(), digest.end());
        manifest.insert(manifest.end(), f.path, f.path + n);
        pg_checkpoint("file-closed");
    }
    Hash seal{};
    if (!sum(manifest.data(), manifest.size(), seal)) return PG_IO;
    manifest.insert(manifest.end(), seal.begin(), seal.end());
    pg_checkpoint("before-manifest");
    const int index = open((work + "/manifest").c_str(), O_WRONLY | O_EXCL | O_CREAT, 0600);
    if (index < 0) return PG_IO;
    pg_checkpoint("manifest-created");
    const size_t body = manifest.size() - seal.size();
    bool index_ok = write_all(index, manifest.data(), body);
    pg_checkpoint("manifest-body");
    if (index_ok) index_ok = write_all(index, seal.data(), seal.size());
    pg_checkpoint("manifest-sealed");
    if (index_ok) index_ok = !pg_simulate("manifest-sync-error") && !fsync(index);
    if (close(index) || !index_ok) return PG_IO;
    pg_checkpoint("manifest-written");
    vector<Row> checked;
    Hash fingerprint{};
    if (pg_simulate("stage-sync-error") || !barrier(work) || !parse(work, next, checked, fingerprint) ||
        fingerprint != seal)
        return PG_IO;
    pg_checkpoint("ready");
    PgView *fresh = nullptr;
    auto opened = pg_open(base->root.c_str(), &fresh);
    std::unique_ptr<PgView> head(fresh);
    if (opened != PG_OK) return opened;
    if (head->sequence != base->sequence || head->maximum != base->maximum ||
        head->identity != base->identity)
        return PG_CONFLICT;
    const auto dest = generation_dir(base->root, next);
    pg_checkpoint("before-publish");
    // All published directories are nonempty. A concurrent winner's directory cannot be replaced.
    if (kind(dest) != Kind::missing || !move_new(work, dest))
        return kind(dest) == Kind::missing ? PG_IO : PG_CONFLICT;
    pending.path.clear();
    pg_checkpoint("published");
    if (pg_simulate("sync-error") || !barrier(base->root)) return PG_UNCERTAIN;
    pg_checkpoint("commit-synced");
    return PG_OK;
}
PgResult pg_compact_offline(const char *root) {
    if (!root) return PG_INVALID;
    vector<uint64_t> seq;
    vector<string> all;
    if (!generations(root, seq, &all)) return PG_IO;
    size_t keep = 0;
    for (uint64_t n : seq) {
        auto dir = generation_dir(root, n);
        vector<Row> rows;
        Hash id{};
        if (!parse(dir, n, rows, id)) continue; // Retain damaged evidence and unknown files.
        if (++keep <= 2) continue;
        const string retired = string(root) + "/.retired-" + hex(n);
        if (!move_new(dir, retired) || !barrier(root)) return PG_IO;
        pg_checkpoint("old-retired");
        if (!reclaim(retired)) return PG_IO;
        pg_checkpoint("old-reclaimed");
    }
    for (const auto &n : all) {
        uint64_t unused;
        const bool temp = n.compare(0, 9, Temp) == 0 && parse_id(n.substr(9), unused);
        const bool retired = n.compare(0, 9, ".retired-") == 0 && parse_id(n.substr(9), unused);
        if ((temp || retired) && kind(string(root) + "/" + n) != Kind::missing &&
            !reclaim(string(root) + "/" + n))
            return PG_IO;
    }
    return barrier(root) ? PG_OK : PG_IO;
}
const char *pg_result(PgResult result) {
    switch (result) {
    case PG_OK:
        return "Saved";
    case PG_IO:
        return "Card I/O error";
    case PG_INVALID:
        return "Invalid group or no intact generation";
    case PG_CONFLICT:
        return "Another transaction committed first. Reopen the profile.";
    case PG_SPACE:
        return "Insufficient microSD space for the new group";
    case PG_UNCERTAIN:
        return "Publication may have completed. Reopen the profile.";
    }
    return "Unknown result";
}
