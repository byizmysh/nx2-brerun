// Included by modimport.cpp: deletion has its own owned staging directory.
namespace {
constexpr char DeleteWork[] = "/.brerun-mod-delete";
constexpr char DeleteMagic[] = "BreRun mod removal 1\n";

bool real_directories(const std::string &path) {
    if (path.empty()) return false;
    size_t offset = path.compare(0, 6, "sdmc:/") == 0 ? 6 : path[0] == '/' ? 1 : 0;
    for (;;) {
        const auto slash = path.find('/', offset);
        if (kind(path.substr(0, slash)) != Kind::dir) return false;
        if (slash == std::string::npos) return true;
        offset = slash + 1;
    }
}

bool removal_tree(const std::string &root, const std::string &relative, IzModRemoval &info,
                  unsigned &nodes, unsigned depth = 0) {
    const auto path = root + (relative.empty() ? "" : "/" + relative);
    struct stat st{};
    if (path.size() >= 0x300 || depth > 16 || ++nodes > 100000 || lstat(path.c_str(), &st)) return false;
    hash(info.catalog, relative);
    if (S_ISREG(st.st_mode)) {
        if (st.st_size < 0 || (uint64_t)st.st_size > UINT64_MAX - info.bytes) return false;
        ++info.files; info.bytes += st.st_size;
        hash(info.catalog, std::to_string(st.st_size) + ":" + std::to_string(st.st_mtime));
        return true;
    }
    if (!S_ISDIR(st.st_mode)) return false; // Never traverse links or special files.
    DIR *dir = opendir(path.c_str());
    if (!dir) return false;
    std::vector<std::string> entries;
    bool ok = true;
    for (;;) {
        errno = 0; const dirent *entry = readdir(dir);
        if (!entry) { ok = !errno; break; }
        const std::string name = entry->d_name;
        if (name == "." || name == "..") continue;
        if (name.find_first_of("/\\\r\n") != std::string::npos || entries.size() >= 100000) { ok = false; break; }
        entries.push_back(name);
    }
    if (closedir(dir) || !ok) return false;
    std::sort(entries.begin(), entries.end());
    for (const auto &name : entries)
        if (!removal_tree(root, relative.empty() ? name : relative + "/" + name, info, nodes, depth + 1)) return false;
    return true;
}

bool home_pack_idle(const std::string &data, const std::string &name) {
    const auto home = data + "/home-resources";
    if (kind(home) == Kind::missing) return true;
    if (kind(home) != Kind::dir) return false;
    DIR *dir = opendir(home.c_str()); if (!dir) return false;
    bool ok = true;
    for (;;) {
        errno = 0; const dirent *entry = readdir(dir);
        if (!entry) { ok = !errno; break; }
        const std::string id = entry->d_name;
        if (id == "." || id == "..") continue;
        const auto title = home + "/" + id, pack = title + "/" + name;
        if (kind(title) != Kind::dir || !card_spelling(title, name)) { ok = false; break; }
        if (kind(pack) == Kind::missing) continue;
        if (kind(pack) != Kind::dir) { ok = false; break; }
        for (const char *record : {"active", "enabling", "disabling", "stage", "plan.tmp"})
            if (kind(pack + "/" + record) != Kind::missing) { ok = false; break; }
        if (!ok) break;
    }
    return !closedir(dir) && ok;
}

bool recover_delete(const std::string &data, Error err) {
    const auto work = data + DeleteWork;
    if (kind(work) == Kind::missing) return true;
    if (!real_directories(data) || kind(work) != Kind::dir)
        return err.fail("The mod deletion folder is unreadable. Its contents were preserved.");
    const auto owner = work + "/owner", payload = work + "/payload";
    if (kind(owner) == Kind::missing)
        return !rmdir(work.c_str()) || err.fail("Unexpected files in the mod deletion folder. They were preserved.");
    const auto record = read_text(owner);
    const std::string head = DeleteMagic;
    if (kind(owner) != Kind::file || record.compare(0, head.size(), head) || record.size() <= head.size() + 5 || record.back() != '\n')
        return err.fail("The mod deletion record is invalid. Its contents were preserved.");
    const auto split = record.find('\n', head.size());
    if (split == std::string::npos) return err.fail("The mod deletion record is invalid. Its contents were preserved.");
    const auto type = record.substr(head.size(), split-head.size()), name = record.substr(split+1, record.size()-split-2);
    if ((type != "zip" && type != "pack") || !component(name) || (type == "zip" && !zip_name(name)))
        return err.fail("The mod deletion record is invalid. Its contents were preserved.");
    if (kind(payload) != Kind::missing) {
        IzModRemoval info{}; unsigned nodes = 0;
        if (!removal_tree(payload, "", info, nodes) || !remove_owned(payload))
            return err.fail("Could not finish deleting the selected mod. Reopen the mod library to retry.");
    }
    return (!unlink(owner.c_str()) && !rmdir(work.c_str())) ||
        err.fail("Could not finish the mod deletion cleanup.");
}
}

bool iz_mod_remove_review(const char *data, const char *name, bool archive, IzModRemoval *out, char *message, size_t room) {
    const Error err{message, room};
    if (message && room) *message = 0;
    if (!data || !name || !out || !component(name) || std::strlen(name) >= sizeof out->name ||
        (archive && !zip_name(name)) || !real_directories(data))
        return err.fail("Select a local mod or ZIP belonging to this game.");
    if (!recover(data, err)) return false;
    const auto parent = std::string(data) + (archive ? "/modsets.inbox" : "/modsets");
    const auto path = parent + "/" + name;
    if (kind(parent) != Kind::dir || !card_spelling(parent, name) || kind(path) != (archive ? Kind::file : Kind::dir))
        return err.fail("The selected mod is missing or is not an ordinary local file or folder.");
    if (!archive && !home_pack_idle(data, name))
        return err.fail("Remove this pack from HOME first, then delete its local copy.");
    const std::string selected_name(name);
    *out = {}; out->archive = archive; out->catalog = UINT64_C(14695981039346656037);
    std::snprintf(out->name, sizeof out->name, "%s", selected_name.c_str());
    unsigned nodes = 0;
    return removal_tree(path, "", *out, nodes) || err.fail("The selected mod contains unreadable files, links or excessive nesting.");
}

bool iz_mod_remove(const char *data, const IzModRemoval *reviewed, char *message, size_t room) {
    const Error err{message, room}; IzModRemoval current{};
    if (!reviewed || !iz_mod_remove_review(data, reviewed->name, reviewed->archive, &current, message, room)) return false;
    if (current.catalog != reviewed->catalog || current.bytes != reviewed->bytes || current.files != reviewed->files)
        return err.fail("The selected mod changed. Review its deletion again.");
    const auto work = std::string(data) + DeleteWork;
    const auto path = std::string(data) + (current.archive ? "/modsets.inbox/" : "/modsets/") + current.name;
    if (mkdir(work.c_str(), 0777) || !create_text(work + "/owner", std::string(DeleteMagic) +
        (current.archive ? "zip\n" : "pack\n") + current.name + "\n"))
        return err.fail("Could not prepare the mod deletion record.");
    checkpoint("delete-record");
    if (!move_new(path, work + "/payload")) return err.fail("Could not move the selected mod for deletion.");
    checkpoint("delete-staged");
    if (!recover_delete(data, err)) return false;
    checkpoint("delete-finished");
    return true;
}
