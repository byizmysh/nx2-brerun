// Included by modsets.cpp; discovery never writes to the Atmosphere tree.
namespace {
constexpr const char *atmosphere_header = "BreRun Atmosphere resources v1\nEnabled: ";

uint64_t atmosphere_title(const char *data) {
    if (!data) return 0;
    const char *name = std::strrchr(data, '/');
    name = name ? name + 1 : data;
    if (!std::strncmp(name, "nsz-", 4) || !std::strncmp(name, "nup-", 4)) name += 4;
    else if (std::strlen(name) != 16 || name-data < 9 || std::memcmp(name-9,"contents/",9)) return 0;
    if (std::strlen(name) != 16 && (std::strlen(name) != 26 || std::strcmp(name + 16, "-layeredfs"))) return 0;
    uint64_t title = 0;
    for (unsigned i = 0; i < 16; ++i) {
        const char c = name[i];
        const int n = c >= '0' && c <= '9' ? c-'0' : c >= 'a' && c <= 'f' ? c-'a'+10 : c >= 'A' && c <= 'F' ? c-'A'+10 : -1;
        if (n < 0) return 0;
        title = (title << 4) | static_cast<unsigned>(n);
    }
    return (title >> 56 == 1 || title >> 56 == 4) ? title : 0;
}

bool atmosphere_preference(const char *data, bool &enabled) {
    enabled = true;
    std::string path = std::string(data) + "/atmosphere.cfg";
    struct stat st{};
    if (lstat(path.c_str(), &st)) {
        if (errno != ENOENT) return false;
        path += ".previous";
        if (lstat(path.c_str(), &st)) return errno == ENOENT;
    }
    if (!S_ISREG(st.st_mode) || st.st_size != static_cast<off_t>(std::strlen(atmosphere_header) + 2)) return false;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char text[96]{};
    const size_t n = std::fread(text, 1, sizeof text, f);
    bool ok = !std::ferror(f) && n == static_cast<size_t>(st.st_size);
    if (std::fclose(f)) ok = false;
    const size_t prefix = std::strlen(atmosphere_header);
    ok = ok && !std::memcmp(text, atmosphere_header, prefix) &&
        (text[prefix] == '0' || text[prefix] == '1') && text[prefix+1] == '\n';
    if (ok) enabled = text[prefix] == '1';
    return ok;
}

// 0: absent, 1: the expected kind, -1: unreadable or an unsafe entry.
int atmosphere_entry(const std::string &path, bool dir) {
    struct stat st{};
    if (lstat(path.c_str(), &st)) return errno == ENOENT ? 0 : -1;
    return (dir ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode)) ? 1 : -1;
}
// Unsupported components are reported only; their type cannot invalidate RomFS.
bool atmosphere_component(const std::string &path) {
    struct stat st{};
    return !lstat(path.c_str(), &st);
}
bool atmosphere_active(const IzAtmosphereMods &mods) {
    return mods.enabled && mods.romfs && !mods.disabled_flag;
}
}

bool iz_atmosphere_inspect(const char *data, IzAtmosphereMods *out) {
    if (!data || !*data || !out) return false;
    *out = {};
    out->program = atmosphere_title(data);
    if (!atmosphere_preference(data, out->enabled)) {
        std::snprintf(out->message, sizeof out->message, "Could not read atmosphere.cfg. Restore the preference before using Atmosphere mods.");
        return false;
    }
    if (!out->program) return true;
    std::snprintf(out->root, sizeof out->root, "sdmc:/atmosphere/contents/%016llx", (unsigned long long)out->program);
    auto invalid = [&]() {
        std::snprintf(out->message, sizeof out->message, "Atmosphere source is unreadable or contains an invalid entry. Inspect the displayed folder.");
        return !out->enabled;
    };
    for (const char *parent : {"sdmc:/atmosphere", "sdmc:/atmosphere/contents"}) {
        const int kind = atmosphere_entry(parent, true);
        if (kind < 0) return invalid();
        if (!kind) return true;
    }
    int found = atmosphere_entry(out->root, true);
    if (!found) {
        char upper[128];
        std::snprintf(upper, sizeof upper, "sdmc:/atmosphere/contents/%016llX", (unsigned long long)out->program);
        found = atmosphere_entry(upper, true);
        if (found > 0) std::strcpy(out->root, upper);
    }
    if (found < 0) return invalid();
    if (!found) return true;
    out->present = true;
    const std::string root = out->root;
    const int flags = atmosphere_entry(root + "/flags", true);
    if (flags < 0) return invalid();
    const int disabled = flags ? atmosphere_entry(root + "/flags/fsmitm_disable.flag", false) : 0;
    const int resources = atmosphere_entry(root + "/romfs", true);
    if (disabled < 0 || resources < 0) return invalid();
    out->disabled_flag = disabled > 0;
    out->romfs = resources > 0;
    out->image = atmosphere_component(root + "/romfs.bin");
    out->code = atmosphere_component(root + "/exefs") || atmosphere_component(root + "/exefs.nsp");
    out->cheats = atmosphere_component(root + "/cheats");
    out->manual = atmosphere_component(root + "/manual_html");
    return true;
}

bool iz_atmosphere_set_enabled(const char *data, bool enabled) {
    if (!data || !atmosphere_title(data)) return false;
    if (mkdir(data, 0777) && errno != EEXIST) return false;
    if (atmosphere_entry(data, true) != 1) return false;
    const auto path = std::string(data) + "/atmosphere.cfg";
    const auto previous = path + ".previous", temporary = path + ".tmp";
    const int active = atmosphere_entry(path, false), temp = atmosphere_entry(temporary, false);
    if (active < 0 || temp < 0 || (temp && unlink(temporary.c_str()))) return false;
    const int fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return false;
    FILE *f = fdopen(fd, "wb");
    if (!f) { close(fd); unlink(temporary.c_str()); return false; }
    bool ok = std::fprintf(f, "%s%d\n", atmosphere_header, enabled ? 1 : 0) > 0 && !std::fflush(f) && !fsync(fileno(f));
    if (std::fclose(f)) ok = false;
    return iz_finish_config(path.c_str(), previous.c_str(), temporary.c_str(), active != 0, ok);
}
