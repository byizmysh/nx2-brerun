#include "../storage_cleanup.h"
#include "bridge.h"
extern "C" {
#include "file_return.h"
}
#include <switch.h>

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <new>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

extern "C" bool iz_layered_switch_kit_location(const char *, uint64_t, char[256]);

namespace {
using Files = std::map<std::string, std::string>;
const char magic[] = "BreRun prepared-copy cleanup 1";
const char hex[] = "0123456789abcdef";

struct Work {
    uint64_t title;
    IzStorageProgress progress;
    void *context;
    IzKitCheck *result;
    std::array<unsigned char, 65536> buffer;

    bool fail(const char *message) {
        if (!result->message[0])
            std::snprintf(result->message, sizeof result->message, "%s", message);
        return false;
    }
    bool ready(bool protect = true) {
        if (progress && !progress(context, result->checked))
            return fail("Cleanup paused. You can resume it here.");
        if (protect && iz_layered_switch_pinned(title))
            return fail("This prepared copy is protected in game settings.");
        if (lfs_in_place() || lfs_language_pending() || iz_return_pending())
            return fail("Reopen BreRun to finish recovering the previous game first.");
        return true;
    }
    bool advance(size_t bytes) {
        result->checked += bytes;
        return !progress || progress(context, result->checked) || fail("Cleanup paused. You can resume it here.");
    }
};

bool verify_progress(void *context, uint64_t checked) {
    auto *w = static_cast<Work *>(context);
    return !w->progress || w->progress(w->context, w->result->checked + checked);
}

bool leaf(const std::string &name) {
    return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\:\t\r\n") == name.npos;
}

bool directory(const std::string &path) {
    struct stat s;
    return !lstat(path.c_str(), &s) && S_ISDIR(s.st_mode);
}

bool safe_directory(const std::string &path) {
    if (path.compare(0, 6, "sdmc:/") || path.size() >= 512)
        return false;
    size_t start = 6;
    while (start < path.size()) {
        auto sep = path.find('/', start);
        if (!leaf(path.substr(start, sep - start)) || !directory(path.substr(0, sep)))
            return false;
        if (sep == path.npos)
            return true;
        start = sep + 1;
    }
    return false;
}

bool missing(const std::string &path) {
    struct stat s;
    return lstat(path.c_str(), &s) && errno == ENOENT;
}

bool target_name(const std::string &target, uint64_t title) {
    char base[120];
    std::snprintf(base, sizeof base, IZ_SWITCH_STAGE_ROOT "/%016llx-", (unsigned long long)title);
    return title && target.compare(0, std::strlen(base), base) == 0 && target.size() == std::strlen(base) + 16 &&
           target.find_first_not_of(hex, std::strlen(base)) == target.npos;
}

bool list(const std::string &path, std::set<std::string> &entries) {
    entries.clear();
    if (!safe_directory(path))
        return false;
    DIR *dir = opendir(path.c_str());
    if (!dir)
        return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        const dirent *entry = readdir(dir);
        if (!entry) {
            ok = errno == 0;
            break;
        }
        std::string name = entry->d_name;
        if (name == "." || name == "..")
            continue;
        if (!leaf(name) || !entries.emplace(name).second) {
            ok = false;
            break;
        }
    }
    return !closedir(dir) && ok;
}

std::string digest(Sha256Context &ctx) {
    unsigned char hash[32];
    sha256ContextGetHash(&ctx, hash);
    std::string out;
    for (unsigned char c : hash) {
        out += hex[c >> 4];
        out += hex[c & 15];
    }
    return out;
}

std::string digest(const std::string &value) {
    Sha256Context sha;
    sha256ContextCreate(&sha);
    sha256ContextUpdate(&sha, value.data(), value.size());
    return digest(sha);
}

bool is_hash(const std::string &s) { return s.size() == 64 && s.find_first_not_of(hex) == s.npos; }

bool same_file(const struct stat &a, const struct stat &b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size && a.st_mtime == b.st_mtime &&
           S_ISREG(a.st_mode) && S_ISREG(b.st_mode);
}

bool file_hash(const std::string &path, Work &work, std::string &out) {
    struct stat before, after;
    if (!safe_directory(path.substr(0, path.rfind('/'))) || lstat(path.c_str(), &before) || !S_ISREG(before.st_mode))
        return false;
    int flags = O_RDONLY;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(path.c_str(), flags);
    if (fd < 0)
        return false;
    Sha256Context sha;
    sha256ContextCreate(&sha);
    bool ok = !fstat(fd, &after) && same_file(before, after);
    while (ok) {
        const auto n = read(fd, work.buffer.data(), work.buffer.size());
        if (n < 0) {
            ok = false;
            break;
        }
        if (!n)
            break;
        sha256ContextUpdate(&sha, work.buffer.data(), n);
        ok = work.advance(n);
    }
    if (close(fd) || !ok || lstat(path.c_str(), &after) || !same_file(before, after))
        return false;
    out = digest(sha);
    return true;
}

bool add_file(const std::string &root, const std::string &relative, Work &work, Files &files) {
    std::string value;
    return file_hash(root + "/" + relative, work, value) && files.emplace(relative, value).second;
}

bool flat(const std::string &root, const std::string &dir, Work &work, Files &files) {
    std::set<std::string> entries;
    if (!list(root + "/" + dir, entries))
        return false;
    files[dir] = "/";
    for (const auto &entry : entries) {
        if (dir == "romfs.bin" && (entry.size() != 2 || entry.find_first_not_of("0123456789") != entry.npos))
            return false;
        if (!add_file(root, dir + "/" + entry, work, files))
            return false;
    }
    return true;
}

bool snapshot(const std::string &root, bool source, Work &work, Files &files) {
    std::set<std::string> entries;
    if (!list(root, entries))
        return false;
    if (!source) {
        for (const auto &n : entries)
            if (n != "exefs" && n != "romfs.bin" && n != "control.nacp" && n != "info.txt")
                return work.fail("The prepared folder contains unrecognized files. Its contents were kept.");
    }
    for (const auto &entry : entries) {
        const std::string &n = entry;
        if (n == "exefs" || (n == "romfs.bin" && directory(root + "/" + n))) {
            if (!flat(root, n, work, files))
                return false;
        } else if (n == "romfs.bin" || n == "control.nacp" || (!source && n == "info.txt") ||
                   (source && (n == "source.id" || n == "update.id" || n.compare(0, 10, "romfs.bin.") == 0))) {
            if (!add_file(root, n, work, files))
                return false;
        } else if (!source)
            return false;
    }
    return true;
}

std::string entries_text(const Files &files) {
    std::string out;
    for (const auto &f : files)
        out += f.second + "\t" + f.first + "\n";
    return out;
}

bool safe_entry(const std::string &s, const std::string &value) {
    if (value == "/")
        return s == "exefs" || s == "romfs.bin";
    if (!is_hash(value))
        return false;
    if (s == "info.txt" || s == "romfs.bin" || s == "control.nacp")
        return true;
    const auto at = s.find('/');
    if (at == s.npos || !leaf(s.substr(at + 1)))
        return false;
    return s.compare(0, at, "exefs") == 0 || (s.compare(0, at, "romfs.bin") == 0 && s.size() == at + 3 &&
                                              s.find_first_not_of("0123456789", at + 1) == s.npos);
}

std::string make_plan(const std::string &target, const std::string &source, const Files &files) {
    const std::string body = std::string(magic) + "\n" + target + "\n" + source + "\n" + entries_text(files);
    return body + "end " + digest(body) + "\n";
}

bool read_plan(const std::string &path, const std::string &target, const std::string &source, Files &files) {
    struct stat s;
    if (lstat(path.c_str(), &s) || !S_ISREG(s.st_mode))
        return false;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    Sha256Context sum;
    sha256ContextCreate(&sum);
    char line[768];
    unsigned row = 0;
    bool ok = true, complete = false;
    while (ok && std::fgets(line, sizeof line, f)) {
        const size_t n = std::strlen(line);
        if (!n || line[n - 1] != '\n' || complete) {
            ok = false;
            break;
        }
        std::string val(line, n - 1);
        if (row >= 3 && val.rfind("end ", 0) == 0) {
            complete = val.substr(4) == digest(sum);
            ok = complete;
            continue;
        }
        sha256ContextUpdate(&sum, line, n);
        if (row == 0)
            ok = val == magic;
        else if (row == 1)
            ok = val == target;
        else if (row == 2)
            ok = val == source;
        else {
            auto tab = val.find('\t');
            ok = tab != val.npos && safe_entry(val.substr(tab + 1), val.substr(0, tab)) &&
                 files.emplace(val.substr(tab + 1), val.substr(0, tab)).second;
        }
        ++row;
    }
    ok = ok && !std::ferror(f) && complete && files.count("info.txt") && files.count("exefs/main") &&
         files.count("exefs/main.npdm");
    return !std::fclose(f) && ok;
}

bool sync_directory(const std::string &path) {
#ifdef __SWITCH__
    (void)path;
    return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
#else
    const int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY);
    if (fd < 0)
        return false;
    const bool ok = !fsync(fd);
    return !close(fd) && ok;
#endif
}

bool write_plan(const std::string &path, const std::string &contents) {
    std::string temp = std::string(IZ_SWITCH_STAGE_ROOT) + "/.cleanup-draft-XXXXXX";
    int fd = mkstemp(temp.data());
    if (fd < 0)
        return false;
    FILE *file = fdopen(fd, "wb");
    bool ok = false;
    if (file) {
        ok = std::fwrite(contents.data(), 1, contents.size(), file) == contents.size() && !std::fflush(file) &&
             !fsync(fd);
        if (std::fclose(file))
            ok = false;
    } else
        close(fd);
    if (ok)
        ok = missing(path) && !rename(temp.c_str(), path.c_str());
    if (!ok)
        unlink(temp.c_str());
    return ok;
}

bool remaining(const Files &current, const Files &plan, bool complete) {
    if (complete && current.size() != plan.size())
        return false;
    for (const auto &f : current) {
        const auto entry = plan.find(f.first);
        if (entry == plan.end() || entry->second != f.second)
            return false;
    }
    return true;
}

bool purge(const std::string &copy, const Files &plan, Work &work) {
    Files current;
    if (!snapshot(copy, false, work, current) || !remaining(current, plan, false))
        return work.fail("A file in the parked copy changed. Its remaining files were kept.");
    for (auto it = current.rbegin(); it != current.rend(); ++it) {
        if (!work.ready())
            return false;
        const std::string path = copy + "/" + it->first;
        if (it->second == "/") {
            if (!safe_directory(path) || rmdir(path.c_str()))
                return false;
        } else {
            std::string hash;
            if (!file_hash(path, work, hash) || hash != it->second || !work.ready() || unlink(path.c_str()))
                return false;
        }
    }
    return safe_directory(copy) && !rmdir(copy.c_str());
}

bool cleanup(const std::string &imported, const std::string &target, Work &w, bool undo) {
    char expected[256];
    if (!target_name(target, w.title) || !safe_directory(IZ_SWITCH_STAGE_ROOT) || !safe_directory(imported) ||
        imported.rfind(IZ_SWITCH_STAGE_ROOT "/", 0) == 0 ||
        !iz_layered_switch_kit_location(imported.c_str(), w.title, expected) || expected != target)
        return w.fail("The original import does not identify this prepared copy.");
    if (!w.ready(!undo))
        return false;
    // The pending receipt precedes the directory rename. Publish the committed
    // receipt before removing any member. A later launch may already have
    // generated a new target, so committed recovery only ever touches copy.
    const auto txn = target + ".reclaim", copy = txn + "/copy", pending = txn + "/prepared",
               committed = txn + "/committed";
    Files sources, plan, current;
    const bool new_txn = missing(txn);
    if (new_txn && undo)
        return w.fail("No parked copy is available for restoration.");
    std::set<std::string> names;
    if (!new_txn && !list(txn, names))
        return false;
    for (const auto &i : names)
        if (i != "copy" && i != "prepared" && i != "committed")
            return w.fail("The cleanup directory contains unrelated files. Review it on the SD card.");
    const bool have_plan = names.count("prepared"), in_progress = names.count("committed");
    if (have_plan && in_progress)
        return false;
    if (!have_plan && !in_progress) {
        if (undo)
            return w.fail("No parked copy is available for restoration.");
        if (names.count("copy") || !safe_directory(target) || !snapshot(target, false, w, plan))
            return w.fail("The prepared folder contains unrecognized or unreadable files.");
    }
    if (!snapshot(imported, true, w, sources))
        return w.fail("The original import could not be read completely.");
    const auto source = digest(entries_text(sources));
    if (!have_plan && !in_progress) {
        IzKitCheck check;
        iz_storage_verify_kit(imported.c_str(), target.c_str(), w.title, verify_progress, &w, &check);
        w.result->checked += check.checked;
        if (!check.verified)
            return w.fail(check.message);
        // Bind the receipt to the same input that passed the bytewise check.
        Files checked_source;
        if (!snapshot(imported, true, w, checked_source) || checked_source != sources || !w.ready())
            return false;
        if (new_txn && (mkdir(txn.c_str(), 0777) || !sync_directory(IZ_SWITCH_STAGE_ROOT)))
            return false;
        if (!write_plan(pending, make_plan(target, source, plan)) || !sync_directory(txn))
            return false;
    } else if (!read_plan(in_progress ? committed : pending, target, source, plan)) {
        return w.fail("The import or cleanup record changed. The remaining files were kept.");
    }
    if (undo) {
        const auto record = in_progress ? committed : pending;
        if (!missing(copy)) {
            if (!missing(target))
                return w.fail("Another prepared copy now occupies this location.");
            if (!snapshot(copy, false, w, current) || !remaining(current, plan, true))
                return w.fail("Part of the copy has been removed. Resume cleanup, then prepare the game again.");
            if (!w.ready(false) || !missing(target) || rename(copy.c_str(), target.c_str()))
                return false;
        } else if (!snapshot(target, false, w, current) || !remaining(current, plan, true)) {
            return w.fail("An intact prepared copy is unavailable. Resume cleanup here.");
        }
        return sync_directory(IZ_SWITCH_STAGE_ROOT) && sync_directory(txn) && !unlink(record.c_str()) &&
               !rmdir(txn.c_str()) && sync_directory(IZ_SWITCH_STAGE_ROOT);
    }
    if (!in_progress) {
        if (missing(copy)) {
            if (!snapshot(target, false, w, current) || !remaining(current, plan, true) || !w.ready() ||
                !missing(copy) || rename(target.c_str(), copy.c_str()))
                return false;
        } else if (!safe_directory(copy))
            return false;
        if (!sync_directory(IZ_SWITCH_STAGE_ROOT) || !sync_directory(txn) || !w.ready() || !missing(committed) ||
            rename(pending.c_str(), committed.c_str()) || !sync_directory(txn))
            return false;
    }
    if (!missing(copy) && !purge(copy, plan, w))
        return false;
    if (!w.ready() || !sync_directory(txn) || unlink(committed.c_str()) || rmdir(txn.c_str()) ||
        !sync_directory(IZ_SWITCH_STAGE_ROOT))
        return false;
    return true;
}
} // namespace

extern "C" bool iz_storage_cleanup_previous(const char *root, const char *folder, IzStorageProgress progress,
                                            void *context) {
    if (std::strcmp(root, IZ_SWITCH_STAGE_ROOT) || !leaf(folder))
        return false;
    const auto target = std::string(root) + "/" + folder;
    const uint64_t title = std::strtoull(folder, nullptr, 16);
    char imported[256];
    if (!target_name(target, title) || !iz_find_prepared_import(target.c_str(), imported))
        return false;
    IzKitCheck outcome;
    iz_storage_cleanup(imported, target.c_str(), title, false, progress, context, &outcome);
    return outcome.verified;
}

extern "C" bool iz_storage_cleanup_pending(const char *prepared, uint64_t title) {
    return target_name(prepared, title) && safe_directory(IZ_SWITCH_STAGE_ROOT) &&
           (!missing(std::string(prepared) + ".reclaim/prepared") ||
            !missing(std::string(prepared) + ".reclaim/committed"));
}

extern "C" void iz_storage_cleanup(const char *imported, const char *prepared, uint64_t title, bool undo,
                                   IzStorageProgress progress, void *context, IzKitCheck *result) {
    *result = {};
    auto *w = new (std::nothrow) Work{title, progress, context, result, {}};
    if (!w) {
        std::strcpy(result->message, "Not enough memory to verify the copy.");
        return;
    }
    const bool ok = cleanup(imported, prepared, *w, undo);
    if (ok) {
        result->verified = true;
        std::strcpy(result->message, undo ? "The intact prepared copy is available again."
                                          : "Prepared copy removed. The original import is available for preparation.");
    } else if (!result->message[0])
        std::strcpy(result->message, "Cleanup could not finish. Check the SD card and retry from this screen.");
    delete w;
}
