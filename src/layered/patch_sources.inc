// SPDX-License-Identifier: GPL-2.0-or-later
// Read-only game-menu details. The launch and patch-selection paths do not call this code.
namespace {
struct SourceRecord { string package, source; };
struct SourceDetails {
    string digest;
    std::vector<SourceRecord> records;
    IzPatchOrigin state = IZ_PATCH_ORIGIN_UNREADABLE;
};
SourceDetails source_details;

template <class Sink> Kind read_source_file(const string &path, uint64_t limit, Sink consume) {
    struct stat expected{}, opened{}, current{};
    if (lstat(path.c_str(), &expected)) return errno == ENOENT ? Kind::missing : Kind::error;
    if (!S_ISREG(expected.st_mode) || expected.st_size < 0 || uint64_t(expected.st_size) > limit) return Kind::error;
    int flags = O_RDONLY;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(path.c_str(), flags);
    if (fd < 0) return Kind::error;
    bool ok = !fstat(fd, &opened) && S_ISREG(opened.st_mode) && opened.st_dev == expected.st_dev &&
              opened.st_ino == expected.st_ino && opened.st_size == expected.st_size;
    FILE *f = fdopen(fd, "rb");
    if (!f) { close(fd); return Kind::error; }
    uint64_t left = ok ? uint64_t(opened.st_size) : 0;
    unsigned char block[32 * 1024];
    while (ok && left) {
        const size_t want = static_cast<size_t>(std::min<uint64_t>(left, sizeof block));
        ok = std::fread(block, 1, want, f) == want && consume(block, want);
        left -= want;
    }
    ok = ok && std::fgetc(f) == EOF && !std::ferror(f) && !lstat(path.c_str(), &current) &&
         S_ISREG(current.st_mode) && current.st_dev == opened.st_dev && current.st_ino == opened.st_ino &&
         current.st_size == opened.st_size && current.st_mtime == opened.st_mtime && current.st_ctime == opened.st_ctime;
#ifdef __linux__
    ok = ok && current.st_mtim.tv_nsec == opened.st_mtim.tv_nsec && current.st_ctim.tv_nsec == opened.st_ctim.tv_nsec;
#endif
    if (std::fclose(f)) ok = false;
    return ok ? Kind::file : Kind::error;
}

string source_file_digest(const string &path) {
    unsigned char result[32];
#ifdef __SWITCH__
    Sha256Context sha;
    sha256ContextCreate(&sha);
    if (read_source_file(path, MaxBytes, [&](const unsigned char *p, size_t n) {
        sha256ContextUpdate(&sha, p, n); return true;
    }) != Kind::file) return {};
    sha256ContextGetHash(&sha, result);
#else
    EVP_MD_CTX *sha = EVP_MD_CTX_new();
    if (!sha) return {};
    unsigned size = 0;
    const bool ok = EVP_DigestInit_ex(sha, EVP_sha256(), nullptr) == 1 &&
        read_source_file(path, MaxBytes, [&](const unsigned char *p, size_t n) {
            return EVP_DigestUpdate(sha, p, n) == 1;
        }) == Kind::file && EVP_DigestFinal_ex(sha, result, &size) == 1 && size == sizeof result;
    EVP_MD_CTX_free(sha);
    if (!ok) return {};
#endif
    return hex_bytes(result, sizeof result);
}

bool source_field(const string &s, size_t limit) {
    if (s.empty() || s.size() > limit || s.find_first_not_of(' ') == string::npos || !utf8(s)) return false;
    return std::none_of(s.begin(), s.end(), [](unsigned char ch) { return ch < 32 || ch == 127; });
}

bool read_source_notes(const std::vector<unsigned char> &bytes, const string &digest, std::vector<SourceRecord> &matches) {
    const string text(bytes.begin(), bytes.end());
    size_t rows = 0;
    for (size_t start = 0; start < text.size();) {
        const size_t end = text.find('\n', start);
        string line = text.substr(start, end == string::npos ? string::npos : end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        start = end == string::npos ? text.size() : end + 1;
        if (line.empty()) continue;
        const size_t middle = line.find('\t', 65);
        if (++rows > 512 || line.size() < 68 || line[64] != '\t' || middle == string::npos) return false;
        const string key = fold(line.substr(0, 64));
        if (key.find_first_not_of("0123456789abcdef") != string::npos) return false;
        const string package = line.substr(65, middle - 65), source = line.substr(middle + 1);
        if (!source_field(package, 96) || !source_field(source, 192)) return false;
        if (key == digest && std::none_of(matches.begin(), matches.end(), [&](const SourceRecord &r) {
                return r.package == package && r.source == source;
            })) matches.push_back({package, source});
    }
    return true;
}
} // namespace

void iz_patch_source_open(int index, const char *data) {
    source_details = {};
    const Patch *p = row(index);
    if (!p) return;
    source_details.digest = source_file_digest(p->path);
    if (source_details.digest.empty()) return;
    source_details.state = IZ_PATCH_ORIGIN_BAD_LIST;
    if (!data || !*data) return;
    Kind root = kind(data);
    if (root == Kind::missing) { source_details.state = IZ_PATCH_ORIGIN_NO_LIST; return; }
    if (root != Kind::dir) return;
    std::vector<unsigned char> notes;
    const Kind result = read_source_file(string(data) + "/patch-sources.tsv", 64 * 1024,
        [&](const unsigned char *p, size_t n) { notes.insert(notes.end(), p, p + n); return true; });
    if (result == Kind::missing) { source_details.state = IZ_PATCH_ORIGIN_NO_LIST; return; }
    if (result != Kind::file || !read_source_notes(notes, source_details.digest, source_details.records)) {
        source_details.records.clear();
        return;
    }
    source_details.state = source_details.records.empty() ? IZ_PATCH_ORIGIN_UNLISTED : IZ_PATCH_ORIGIN_MATCH;
}

IzPatchOrigin iz_patch_source_state(void) { return source_details.state; }
const char *iz_patch_source_digest(void) { return source_details.digest.c_str(); }
int iz_patch_source_count(void) { return static_cast<int>(source_details.records.size()); }
const char *iz_patch_source_package(int i) {
    return i >= 0 && size_t(i) < source_details.records.size() ? source_details.records[i].package.c_str() : "";
}
const char *iz_patch_source_location(int i) {
    return i >= 0 && size_t(i) < source_details.records.size() ? source_details.records[i].source.c_str() : "";
}
