// ZIP keeps its existing minizip reader. 7z uses libarchive's streaming reader;
// no external programs, extraction-to-disk API, or other formats are enabled.
// 7z stores UTF-16 names. libarchive converts them through LC_CTYPE; use a
// private thread locale and restore it, never setlocale() on the UI process.
struct ArchiveLocale {
    locale_t utf8 = nullptr, previous = nullptr;
    explicit ArchiveLocale(bool enabled) {
        if (enabled) {
            utf8 = newlocale(LC_CTYPE_MASK, "C.UTF-8", nullptr);
            if (utf8) previous = uselocale(utf8);
        }
    }
    ~ArchiveLocale() {
        if (previous) uselocale(previous);
        if (utf8) freelocale(utf8);
    }
};

struct ModArchive {
    std::string path;
    const bool seven;
    ArchiveLocale locale;
    unzFile zip = nullptr;
    struct archive *reader = nullptr;
    FILE *input = nullptr;
    bool first = true, opened = false;
    bool (*stop)(void *);
    void *context;
    uint64_t fingerprint = 0;
    std::vector<unsigned char> buffer;

    ModArchive(const std::string &name, bool (*cancel)(void *) = nullptr, void *ctx = nullptr)
        : path(name), seven(iz_mod_archive_suffix(name.c_str()) == 3), locale(seven), stop(cancel), context(ctx), buffer(seven ? 64 * 1024 : 0) {}
    ~ModArchive() { close(); }
    bool cancelled() const { return stop && stop(context); }
    void close() {
        if (reader) archive_read_free(reader);
        if (input) std::fclose(input);
        if (zip) { if (opened) unzCloseCurrentFile(zip); unzClose(zip); }
        reader = nullptr; input = nullptr; zip = nullptr; opened = false;
    }
    static la_ssize_t read(struct archive *, void *ctx, const void **bytes) {
        auto &self = *static_cast<ModArchive *>(ctx);
        if (self.cancelled()) return -1;
        *bytes = self.buffer.data();
        const auto size = std::fread(self.buffer.data(), 1, self.buffer.size(), self.input);
        return std::ferror(self.input) ? -1 : static_cast<la_ssize_t>(size);
    }
    static la_int64_t seek(struct archive *, void *ctx, la_int64_t at, int whence) {
        auto &self = *static_cast<ModArchive *>(ctx);
        if (self.cancelled() || fseeko(self.input, at, whence)) return ARCHIVE_FATAL;
        return ftello(self.input);
    }
    bool reset() {
        close(); first = true;
        if (cancelled()) return false;
        if (!seven) return (zip = unzOpen64(path.c_str()));
        if (!locale.previous) return false;
        input = std::fopen(path.c_str(), "rb");
        unsigned char signature[8];
        if (!input || std::fread(signature, 1, sizeof signature, input) != sizeof signature ||
            std::memcmp(signature, "7z\xbc\xaf\x27\x1c", 6) || signature[6] || fseeko(input, 0, SEEK_SET)) return false;
        reader = archive_read_new();
        return reader && archive_read_support_filter_none(reader) == ARCHIVE_OK &&
            archive_read_support_format_7zip(reader) == ARCHIVE_OK &&
            archive_read_set_seek_callback(reader, seek) == ARCHIVE_OK &&
            archive_read_open(reader, this, nullptr, read, nullptr) == ARCHIVE_OK;
    }
    bool content_fingerprint(uint64_t &value) {
        FILE *file = std::fopen(path.c_str(), "rb");
        if (!file) return false;
        value = UINT64_C(14695981039346656037);
        bool ok = true;
        for (size_t n; (n = std::fread(buffer.data(), 1, buffer.size(), file));) {
            if (cancelled()) { ok = false; break; }
            for (size_t i = 0; i < n; ++i) value = (value ^ buffer[i]) * UINT64_C(1099511628211);
        }
        ok = ok && !std::ferror(file);
        return !std::fclose(file) && ok;
    }
    // Returns 1 for an entry, 0 for EOF, -1 for any warning or failure.
    int next(Entry &entry) {
        if (cancelled()) return -1;
        if (seven) {
            struct archive_entry *meta = nullptr;
            const int status = archive_read_next_header(reader, &meta);
            if (status == ARCHIVE_EOF) return 0;
            if (status != ARCHIVE_OK || archive_format(reader) != ARCHIVE_FORMAT_7ZIP ||
                archive_entry_is_encrypted(meta) || archive_entry_symlink(meta) || archive_entry_hardlink(meta) ||
                archive_entry_sparse_count(meta) || !archive_entry_size_is_set(meta)) return -1;
            const auto type = archive_entry_filetype(meta);
            if (type != AE_IFREG && type != AE_IFDIR) return -1;
            const char *name = archive_entry_pathname_utf8(meta);
            const auto size = archive_entry_size(meta);
            if (!name || size < 0 || (type == AE_IFDIR && size)) return -1;
            entry = {name, type == AE_IFDIR, static_cast<uint64_t>(size), 0, false, name};
            if (entry.dir && !entry.path.empty() && entry.path.back() == '/') entry.path.pop_back();
            return 1;
        }
        const int status = first ? unzGoToFirstFile(zip) : unzGoToNextFile(zip);
        first = false;
        if (status == UNZ_END_OF_LIST_OF_FILE) return 0;
        if (status != UNZ_OK) return -1;
        char bytes[362]; unz_file_info64 meta{};
        if (unzGetCurrentFileInfo64(zip, &meta, bytes, sizeof bytes, nullptr, 0, nullptr, 0) != UNZ_OK ||
            !meta.size_filename || meta.size_filename >= sizeof bytes) return -1;
        const std::string name(bytes, meta.size_filename);
        const bool dir = name.back() == '/';
        const unsigned mode = (meta.external_fa >> 16) & 0170000;
        if ((mode && mode != (dir ? 0040000u : 0100000u)) || (meta.external_fa & 0x08) ||
            ((meta.external_fa & 0x10) && !dir) || (meta.flag & ~(0x800u | 8u | 6u)) ||
            (meta.compression_method != 0 && meta.compression_method != Z_DEFLATED)) return -1;
        entry = {dir ? name.substr(0, name.size()-1) : name, dir, meta.uncompressed_size, meta.crc, true, name};
        return 1;
    }
    bool begin_file() {
        if (seven) return true;
        return opened = unzOpenCurrentFile(zip) == UNZ_OK;
    }
    int read_file(void *bytes, size_t size) {
        if (cancelled()) return -1;
        return seven ? static_cast<int>(archive_read_data(reader, bytes, size)) : unzReadCurrentFile(zip, bytes, size);
    }
    bool finish_file() {
        if (seven) return true; // read_file() consumed EOF and checked the 7z CRC.
        if (!opened) return false;
        opened = false;
        return unzCloseCurrentFile(zip) == UNZ_OK;
    }
};
